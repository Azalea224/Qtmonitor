// Fixture-based tests for the /proc and /sys parsers.
//
// Every provider takes a filesystem root that is prepended to the paths it
// reads. The application leaves it empty and gets the real system; these
// tests point it at a temporary directory seeded from tests/fixtures, so the
// parsing and the delta arithmetic run against known input.
//
// The delta arithmetic is the reason this file exists. Rates are a counter
// difference divided by elapsed time, and that is exactly the kind of code
// that fails silently: a wrong divisor, an unhandled counter reset or an
// off-by-one in a column index still produces a number that looks plausible
// on screen. Each case below pins one of those down to an exact expected
// value.

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>

#include "providers/appidentity.h"
#include "providers/batteryprovider.h"
#include "providers/cpuprovider.h"
#include "providers/diskprovider.h"
#include "providers/drmgpuprovider.h"
#include "providers/gpuprovider.h"
#include "providers/gpusensors.h"
#include "providers/hwmonprovider.h"
#include "providers/memoryprovider.h"
#include "providers/networkprovider.h"
#include "providers/nvtopgpuprovider.h"
#include "providers/processname.h"
#include "providers/processdetails.h"
#include "providers/servicedata.h"
#include "tabs/coregrid.h"

namespace {

constexpr double kEpsilon = 1e-6;

QString fixturePath(const QString &name)
{
    return QStringLiteral(QTMONITOR_FIXTURE_DIR "/") + name;
}

// Copies a fixture to <root>/<relativePath>, creating the directories. Used
// both to seed a root and to swap a file between two samples, which is how a
// counter delta is staged.
bool place(const QString &root, const QString &fixture, const QString &relativePath)
{
    const QString target = root + QLatin1Char('/') + relativePath;
    if (!QDir().mkpath(QFileInfo(target).path())) {
        return false;
    }
    QFile::remove(target);
    return QFile::copy(fixturePath(fixture), target);
}

bool writeFile(const QString &path, const QByteArray &contents)
{
    if (!QDir().mkpath(QFileInfo(path).path())) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    return file.write(contents) == contents.size();
}

// Minimal /sys/block entry: enough attributes for enumerateDevices() to
// accept the device and read its size.
bool makeBlockDevice(const QString &root, const QString &name, quint64 sectors,
                     bool rotational, bool removable)
{
    const QString base = root + QStringLiteral("/sys/block/") + name;
    return writeFile(base + QStringLiteral("/size"),
                     QByteArray::number(qulonglong(sectors)) + "\n")
        && writeFile(base + QStringLiteral("/queue/rotational"),
                     rotational ? "1\n" : "0\n")
        && writeFile(base + QStringLiteral("/removable"),
                     removable ? "1\n" : "0\n");
}

// Minimal /sys/class/net entry. `deviceTarget` non-empty makes the interface
// look physical by creating the "device" symlink the provider probes for.
bool makeNetDevice(const QString &root, const QString &name, int type,
                   const QString &deviceTarget)
{
    const QString base = root + QStringLiteral("/sys/class/net/") + name;
    if (!writeFile(base + QStringLiteral("/type"), QByteArray::number(type) + "\n")
        || !writeFile(base + QStringLiteral("/operstate"), "up\n")
        || !writeFile(base + QStringLiteral("/mtu"), "1500\n")) {
        return false;
    }
    if (deviceTarget.isEmpty()) {
        return true;
    }
    const QString devicesDir = root + QStringLiteral("/sys/devices/") + deviceTarget;
    return QDir().mkpath(devicesDir)
        && QFile::link(devicesDir, base + QStringLiteral("/device"));
}

// Minimal /sys/class/drm entry. A GPU is a bare "cardN" whose device symlink
// resolves into the device tree and whose driver symlink names the module.
bool makeDrmCard(const QString &root, const QString &node, const QString &pciAddress,
                 const QString &driver, const QString &vendorId)
{
    const QString devicesDir =
        root + QStringLiteral("/sys/devices/pci0000:00/") + pciAddress;
    const QString driversDir = root + QStringLiteral("/sys/bus/pci/drivers/") + driver;
    if (!QDir().mkpath(devicesDir) || !QDir().mkpath(driversDir)) {
        return false;
    }
    if (!vendorId.isEmpty()
        && !writeFile(devicesDir + QStringLiteral("/vendor"),
                      ("0x" + vendorId + "\n").toLatin1())) {
        return false;
    }
    if (!writeFile(devicesDir + QStringLiteral("/device"), "0x1234\n")) {
        return false;
    }
    if (!QFile::exists(devicesDir + QStringLiteral("/driver"))
        && !QFile::link(driversDir, devicesDir + QStringLiteral("/driver"))) {
        return false;
    }
    const QString nodeDir = root + QStringLiteral("/sys/class/drm/") + node;
    return QDir().mkpath(nodeDir)
        && QFile::link(devicesDir, nodeDir + QStringLiteral("/device"));
}

// Minimal hwmon chip. `attributes` maps a sysfs attribute name to its raw
// contents, so a test writes exactly the registers the real chip publishes —
// including the ones that publish nonsense.
bool makeHwmonChip(const QString &root, const QString &node, const QString &name,
                   const QHash<QString, QByteArray> &attributes)
{
    const QString base = root + QStringLiteral("/sys/class/hwmon/") + node;
    if (!writeFile(base + QStringLiteral("/name"), name.toUtf8() + "\n")) {
        return false;
    }
    for (auto it = attributes.cbegin(); it != attributes.cend(); ++it) {
        if (!writeFile(base + QLatin1Char('/') + it.key(), it.value() + "\n")) {
            return false;
        }
    }
    return true;
}

// Finds a chip by its sysfs node name; the provider sorts, so index is not
// a safe way to address one.
const SensorChipInfo *chipById(const QVector<SensorChipInfo> &chips, const QString &id)
{
    for (const SensorChipInfo &chip : chips) {
        if (chip.id == id) {
            return &chip;
        }
    }
    return nullptr;
}

double readingFor(const QVector<SensorChipSnapshot> &snapshots, const QString &chipId,
                  const QString &channelId)
{
    for (const SensorChipSnapshot &snapshot : snapshots) {
        if (snapshot.chipId != chipId) {
            continue;
        }
        for (const SensorReading &reading : snapshot.readings) {
            if (reading.channelId == channelId) {
                return reading.value;
            }
        }
    }
    return -99.0; // distinct from the -1 that means "present but unreadable"
}

const SensorChannelInfo *channelById(const SensorChipInfo &chip, const QString &id)
{
    for (const SensorChannelInfo &channel : chip.channels) {
        if (channel.id == id) {
            return &channel;
        }
    }
    return nullptr;
}

} // namespace

class TestProviders : public QObject
{
    Q_OBJECT

private slots:
    void cpuFirstSampleReportsNoUsage();
    void cpuDerivesPerCoreUtilisation();
    void cpuCoreCountExcludesAggregateLine();
    void cpuMeanFrequency();
    void cpuMissingProcIsNotAvailable();
    void cpuReadsSystemCounts();
    void cpuUnreadableSystemCountsAreUnknown();

    void memoryParsesMeminfo();
    void memoryUsedIsTotalMinusAvailable();
    void memorySwapUsedIsTotalMinusFree();
    void memoryParsesCacheAndCommit();
    void memoryCompositionAddsUpToTotal();

    void networkFirstSampleHasNoRate();
    void networkDerivesRatesFromDelta();
    void networkCounterResetProducesNoRate();
    void networkParsesNameWithNoSpaceAfterColon();
    void networkExcludesLoopback();

    void diskFirstSampleHasNoRate();
    void diskDerivesRatesFromDelta();
    void diskActivePercentIsClamped();
    void diskCounterResetProducesNoRate();
    void diskEnumeratesWholeDevicesOnly();

    void gpuDiscoversCardNodesNotConnectors();
    void gpuSkipsNonGpuDrivers();
    void gpuMarksNvidiaUnmeasurable();

    void nvtopParsesDeviceReadings();
    void nvtopKeepsMeasuredZeroDistinctFromNull();
    void nvtopSurvivesUnescapedCommandLine();
    void nvtopRejectsNonJsonOutput();
    void nvtopSplitsStreamedDocuments();
    void nvtopMatchesByVendorBeforeOrder();
    void nvtopMatchesIdenticalCardsInOrder();
    void nvtopLeavesUnseenCardsUnmatched();
    void nvtopUnknownVendorCannotTakeAConfirmedCard();
    void nvtopSurvivesCommandLineAsLastField();
    void nvtopParsesFormatVersion1();
    void nvtopRejectsUnknownFormatVersion();
    void nvtopSplitsRecordSequence();
    void nvtopMatchesByPciAddress();
    void processNameCompletesWhatTheKernelCut_data();
    void processNameCompletesWhatTheKernelCut();
    void gpuOverlayPrefersPrimaryFieldByField();
    void gpuMergedDevicesKeepDrmOrder();

    void sensorsScalesEachChannelKind();
    void sensorsDoesNotScaleFanSpeed();
    void sensorsSynthesizesLabelWhenChipPublishesNone();
    void sensorsRejectsImplausibleLimits();
    void sensorsUnreadableChannelIsNotZero();
    void sensorsSkipsChipsWithNoReadableChannel();
    void sensorsNumbersOnlyAmbiguousDisplayNames();
    void sensorsIgnoresIntrusionAttribute();
    void sensorsOrdersChipsNumerically();
    void sensorsFallsBackToPowerAverage();
    void sensorsRecordsParentDevice();
    void gpuSensorsListOnlyCardsHwmonCannotSee();
    void gpuSensorsKeepMeasuredZeroDistinctFromUnknown();

    void appsParseApplicationUnits();
    void appsIndexSkipsEntriesThatAreNotOpenApps();
    void appsAssignFollowsUnitsThenParents();
    void appsIgnoreOtherUsersAndKernelThreads();
    void nvtopParsesProcessGpuMemory();
    void detailsReadMainProcessFacts();
    void detailsMarkUnreadableFields();
    void servicesReadCgroupUsage();
    void servicesCpuShareFromCgroupDeltas();

    void diskLeavesOutZramUsedAsSwap();
    void memoryReadsZramSwapDevices();

    void batteryPeripheralNamedFromHidDevice();
    void batterySystemFromEnergyAttributes();
    void batterySystemFromChargeAttributes();
    void batteryCapacityLevelOnly();
    void batterySkipsMainsAndAbsentPacks();
    void batteryRemovedBetweenSamplesDisappears();

    void coreGridFitsTallWindow();
    void coreGridAvoidsOrphanRow();
    void coreGridKeepsLayoutOnSmallResize();
};

// --------------------------------------------------------------------- CPU

void TestProviders::cpuFirstSampleReportsNoUsage()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-stat-t0"),
                  QStringLiteral("proc/stat")));

    ProcfsCpuProvider provider(root.path());
    const CpuSnapshot first = provider.sample();

    // No previous reading exists, so there is no delta to divide. Reporting
    // anything but zero here would mean deriving utilisation from totals
    // accumulated since boot.
    QCOMPARE(first.totalPercent, 0.0);
    for (const double percent : first.perCorePercents) {
        QCOMPARE(percent, 0.0);
    }
}

void TestProviders::cpuDerivesPerCoreUtilisation()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-stat-t0"),
                  QStringLiteral("proc/stat")));

    ProcfsCpuProvider provider(root.path());
    provider.sample(); // baseline

    QVERIFY(place(root.path(), QStringLiteral("proc-stat-t1"),
                  QStringLiteral("proc/stat")));
    const CpuSnapshot second = provider.sample();

    // Between t0 and t1 every core advances 100 total jiffies, of which
    // 100 / 50 / 0 / 75 are idle.
    QCOMPARE(second.perCorePercents.size(), 4);
    QVERIFY(qAbs(second.perCorePercents.at(0) - 0.0) < kEpsilon);
    QVERIFY(qAbs(second.perCorePercents.at(1) - 50.0) < kEpsilon);
    QVERIFY(qAbs(second.perCorePercents.at(2) - 100.0) < kEpsilon);
    QVERIFY(qAbs(second.perCorePercents.at(3) - 25.0) < kEpsilon);

    // The aggregate line is read directly rather than averaged, but it must
    // agree with the mean of the cores: 400 total, 225 idle.
    QVERIFY(qAbs(second.totalPercent - 43.75) < kEpsilon);

    QCOMPARE(second.contextSwitches, quint64(9876543));
    QCOMPARE(second.interrupts, quint64(1234567));
}

void TestProviders::cpuCoreCountExcludesAggregateLine()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-stat-t0"),
                  QStringLiteral("proc/stat")));

    ProcfsCpuProvider provider(root.path());
    // /proc/stat carries five "cpu" lines: one aggregate and four cores. An
    // off-by-one here would put a phantom core in the per-core grid.
    QCOMPARE(provider.sample().coreCount, 4);
}

void TestProviders::cpuMeanFrequency()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-stat-t0"),
                  QStringLiteral("proc/stat")));
    QVERIFY(place(root.path(), QStringLiteral("proc-cpuinfo"),
                  QStringLiteral("proc/cpuinfo")));

    ProcfsCpuProvider provider(root.path());
    // 2400 + 3200 + 3600 + 2800 = 12000 MHz over four cores = 3.0 GHz.
    QVERIFY(qAbs(provider.sample().currentFreqGhz - 3.0) < kEpsilon);
}

void TestProviders::cpuMissingProcIsNotAvailable()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    ProcfsCpuProvider provider(root.path());
    QVERIFY(!provider.isAvailable());
}

void TestProviders::cpuReadsSystemCounts()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-stat-t0"),
                  QStringLiteral("proc/stat")));
    // Three PIDs plus directories that are not processes.
    for (const char *dir : {"proc/1", "proc/42", "proc/4242", "proc/sys/fs", "proc/net"}) {
        QVERIFY(QDir().mkpath(root.filePath(QLatin1String(dir))));
    }
    QVERIFY(writeFile(root.filePath(QStringLiteral("proc/loadavg")),
                      "0.52 0.58 0.59 2/1234 5678\n"));
    QVERIFY(writeFile(root.filePath(QStringLiteral("proc/sys/fs/file-nr")),
                      "4096\t0\t9223372036854775807\n"));
    QVERIFY(writeFile(root.filePath(QStringLiteral("proc/uptime")),
                      "12345.67 98765.43\n"));

    ProcfsCpuProvider provider(root.path());
    const CpuSnapshot snapshot = provider.sample();
    QCOMPARE(snapshot.processCount, 3);
    QCOMPARE(snapshot.threadCount, 1234);
    QCOMPARE(snapshot.openFiles, qint64(4096));
    QVERIFY(qAbs(snapshot.uptimeSeconds - 12345.67) < kEpsilon);
}

void TestProviders::cpuUnreadableSystemCountsAreUnknown()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-stat-t0"),
                  QStringLiteral("proc/stat")));

    // Only /proc/stat: every count is "not read", never a measured zero.
    ProcfsCpuProvider provider(root.path());
    const CpuSnapshot snapshot = provider.sample();
    QCOMPARE(snapshot.processCount, -1);
    QCOMPARE(snapshot.threadCount, -1);
    QCOMPARE(snapshot.openFiles, qint64(-1));
    QVERIFY(snapshot.uptimeSeconds < 0.0);
}

// ------------------------------------------------------------------ Memory

void TestProviders::memoryParsesMeminfo()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-meminfo"),
                  QStringLiteral("proc/meminfo")));

    ProcfsMemoryProvider provider(root.path());
    QVERIFY(provider.isAvailable());
    const MemorySnapshot snapshot = provider.sample();

    // meminfo is in KiB; the snapshot is in bytes.
    QCOMPARE(snapshot.memTotalBytes, quint64(32768000) * 1024);
    QCOMPARE(snapshot.memAvailableBytes, quint64(16384000) * 1024);
    QCOMPARE(snapshot.swapTotalBytes, quint64(8388608) * 1024);
    QCOMPARE(snapshot.swapFreeBytes, quint64(4194304) * 1024);
}

void TestProviders::memoryUsedIsTotalMinusAvailable()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-meminfo"),
                  QStringLiteral("proc/meminfo")));

    ProcfsMemoryProvider provider(root.path());
    const MemorySnapshot snapshot = provider.sample();

    // MemAvailable, not MemFree: cache and reclaimable slab are available to
    // a new allocation, so counting them as used overstates pressure. That
    // choice is the difference between 16 GiB and 24 GiB used here.
    QCOMPARE(snapshot.memUsedBytes, quint64(32768000 - 16384000) * 1024);
}

void TestProviders::memorySwapUsedIsTotalMinusFree()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-meminfo"),
                  QStringLiteral("proc/meminfo")));

    ProcfsMemoryProvider provider(root.path());
    QCOMPARE(provider.sample().swapUsedBytes, quint64(8388608 - 4194304) * 1024);
}

void TestProviders::memoryParsesCacheAndCommit()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-meminfo"),
                  QStringLiteral("proc/meminfo")));

    const MemorySnapshot snapshot = ProcfsMemoryProvider(root.path()).sample();
    QCOMPARE(snapshot.memFreeBytes, quint64(8192000) * 1024);
    // Cached plus Buffers, as free(1) reports buff/cache.
    QCOMPARE(snapshot.cachedBytes, quint64(8388608 + 524288) * 1024);
    // Dirty plus Writeback: both are cache that is not yet on disk.
    QCOMPARE(snapshot.dirtyBytes, quint64(1024 + 1024) * 1024);
    QCOMPARE(snapshot.committedBytes, quint64(20000000) * 1024);
    QCOMPARE(snapshot.commitLimitBytes, quint64(24772608) * 1024);
}

void TestProviders::memoryCompositionAddsUpToTotal()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-meminfo"),
                  QStringLiteral("proc/meminfo")));

    const MemorySnapshot snapshot = ProcfsMemoryProvider(root.path()).sample();
    // Available 16384000 = free 8192000 + dirty 2048 + cache 8189952.
    QCOMPARE(snapshot.compositionFreeBytes, quint64(8192000) * 1024);
    QCOMPARE(snapshot.compositionDirtyBytes, quint64(2048) * 1024);
    QCOMPARE(snapshot.compositionCacheBytes, quint64(8189952) * 1024);
    QCOMPARE(snapshot.memUsedBytes + snapshot.compositionDirtyBytes
                 + snapshot.compositionCacheBytes + snapshot.compositionFreeBytes,
             snapshot.memTotalBytes);
}

// ----------------------------------------------------------------- Network

void TestProviders::networkFirstSampleHasNoRate()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeNetDevice(root.path(), QStringLiteral("eth0"), 1,
                          QStringLiteral("pci0000:00/0000:4d:00.0")));
    QVERIFY(place(root.path(), QStringLiteral("proc-net-dev-t0"),
                  QStringLiteral("proc/net/dev")));

    ProcfsNetworkProvider provider(root.path());
    const QVector<NetworkSnapshot> first = provider.sampleWithElapsed(0.0);
    QCOMPARE(first.size(), 1);
    QCOMPARE(first.first().receiveBytesPerSec, 0.0);
    QCOMPARE(first.first().sendBytesPerSec, 0.0);
    // Totals are still reported on the first sample; only the rates wait.
    QCOMPARE(first.first().receiveTotalBytes, quint64(1000000));
}

void TestProviders::networkDerivesRatesFromDelta()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeNetDevice(root.path(), QStringLiteral("eth0"), 1,
                          QStringLiteral("pci0000:00/0000:4d:00.0")));
    QVERIFY(place(root.path(), QStringLiteral("proc-net-dev-t0"),
                  QStringLiteral("proc/net/dev")));

    ProcfsNetworkProvider provider(root.path());
    provider.sampleWithElapsed(0.0);

    QVERIFY(place(root.path(), QStringLiteral("proc-net-dev-t1"),
                  QStringLiteral("proc/net/dev")));
    const QVector<NetworkSnapshot> second = provider.sampleWithElapsed(2000.0);

    QCOMPARE(second.size(), 1);
    // +1048576 bytes received over 2 s = 512 KiB/s; +524288 sent = 256 KiB/s.
    // The interval is supplied rather than measured, so this is exact.
    QVERIFY(qAbs(second.first().receiveBytesPerSec - 524288.0) < kEpsilon);
    QVERIFY(qAbs(second.first().sendBytesPerSec - 262144.0) < kEpsilon);
    QCOMPARE(second.first().receiveDrops, quint64(14));
}

void TestProviders::networkCounterResetProducesNoRate()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeNetDevice(root.path(), QStringLiteral("wlan0"), 1,
                          QStringLiteral("pci0000:00/0000:03:00.0")));
    QVERIFY(place(root.path(), QStringLiteral("proc-net-dev-t0"),
                  QStringLiteral("proc/net/dev")));

    ProcfsNetworkProvider provider(root.path());
    provider.sampleWithElapsed(0.0);

    QVERIFY(place(root.path(), QStringLiteral("proc-net-dev-t1"),
                  QStringLiteral("proc/net/dev")));
    const QVector<NetworkSnapshot> second = provider.sampleWithElapsed(2000.0);

    // wlan0's counters go backwards between the two fixtures, which is what
    // an interface that went away and came back looks like. Subtracting
    // unsigned counters in the wrong order would wrap to an enormous
    // positive rate and spike the graph, so the interval is skipped instead.
    QCOMPARE(second.size(), 1);
    QCOMPARE(second.first().receiveBytesPerSec, 0.0);
    QCOMPARE(second.first().sendBytesPerSec, 0.0);
}

void TestProviders::networkParsesNameWithNoSpaceAfterColon()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeNetDevice(root.path(), QStringLiteral("verylongifname0"), 1,
                          QStringLiteral("pci0000:00/0000:05:00.0")));
    QVERIFY(place(root.path(), QStringLiteral("proc-net-dev-t0"),
                  QStringLiteral("proc/net/dev")));

    ProcfsNetworkProvider provider(root.path());
    const QVector<NetworkSnapshot> snapshots = provider.sampleWithElapsed(0.0);

    // The name field is right-aligned in a fixed width, so a long enough name
    // leaves no space between the colon and the first value. Splitting the
    // line on whitespace would fold the name and the byte count into one
    // token and silently lose the interface.
    QCOMPARE(snapshots.size(), 1);
    QCOMPARE(snapshots.first().id, QStringLiteral("verylongifname0"));
    QCOMPARE(snapshots.first().receiveTotalBytes, quint64(12345678));
    QCOMPARE(snapshots.first().sendTotalBytes, quint64(87654321));
}

void TestProviders::networkExcludesLoopback()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeNetDevice(root.path(), QStringLiteral("lo"), 772, QString()));
    QVERIFY(makeNetDevice(root.path(), QStringLiteral("eth0"), 1,
                          QStringLiteral("pci0000:00/0000:4d:00.0")));
    QVERIFY(place(root.path(), QStringLiteral("proc-net-dev-t0"),
                  QStringLiteral("proc/net/dev")));

    ProcfsNetworkProvider provider(root.path());
    const QVector<NetworkDeviceInfo> devices = provider.devices();

    // Loopback is always up and always fast; a permanent sidebar row for it
    // would say nothing about the machine's connectivity.
    QCOMPARE(devices.size(), 1);
    QCOMPARE(devices.first().id, QStringLiteral("eth0"));
}

// -------------------------------------------------------------------- Disk

void TestProviders::diskFirstSampleHasNoRate()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeBlockDevice(root.path(), QStringLiteral("nvme0n1"), 2000409264,
                            false, false));
    QVERIFY(place(root.path(), QStringLiteral("proc-diskstats-t0"),
                  QStringLiteral("proc/diskstats")));

    ProcfsDiskProvider provider(root.path());
    const QVector<DiskSnapshot> first = provider.sampleWithElapsed(0.0);
    QCOMPARE(first.size(), 1);
    QCOMPARE(first.first().readBytesPerSec, 0.0);
    QCOMPARE(first.first().writeBytesPerSec, 0.0);
    QCOMPARE(first.first().activePercent, 0.0);
}

void TestProviders::diskDerivesRatesFromDelta()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeBlockDevice(root.path(), QStringLiteral("nvme0n1"), 2000409264,
                            false, false));
    QVERIFY(place(root.path(), QStringLiteral("proc-diskstats-t0"),
                  QStringLiteral("proc/diskstats")));

    ProcfsDiskProvider provider(root.path());
    provider.sampleWithElapsed(0.0);

    QVERIFY(place(root.path(), QStringLiteral("proc-diskstats-t1"),
                  QStringLiteral("proc/diskstats")));
    const QVector<DiskSnapshot> second = provider.sampleWithElapsed(2000.0);

    QCOMPARE(second.size(), 1);
    const DiskSnapshot &disk = second.first();

    // diskstats counts 512-byte sectors regardless of the device's real
    // block size. +4096 sectors read = 2 MiB over 2 s = 1 MiB/s.
    QVERIFY(qAbs(disk.readBytesPerSec - 1048576.0) < kEpsilon);
    // +2048 sectors written = 1 MiB over 2 s = 512 KiB/s.
    QVERIFY(qAbs(disk.writeBytesPerSec - 524288.0) < kEpsilon);
    // io_ticks advanced 500 ms across a 2000 ms interval.
    QVERIFY(qAbs(disk.activePercent - 25.0) < kEpsilon);
    // Weighted io_ticks advanced 3000 ms across 2000 ms: a mean of 1.5
    // requests in flight. This is deliberately allowed to exceed 1 — that is
    // what a queue building up looks like.
    QVERIFY(qAbs(disk.avgQueueLength - 1.5) < kEpsilon);
    QCOMPARE(disk.inFlight, 2);
}

void TestProviders::diskActivePercentIsClamped()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeBlockDevice(root.path(), QStringLiteral("zram0"), 16777216,
                            false, false));
    QVERIFY(place(root.path(), QStringLiteral("proc-diskstats-t0"),
                  QStringLiteral("proc/diskstats")));

    ProcfsDiskProvider provider(root.path());
    provider.sampleWithElapsed(0.0);

    QVERIFY(place(root.path(), QStringLiteral("proc-diskstats-t1"),
                  QStringLiteral("proc/diskstats")));
    const QVector<DiskSnapshot> second = provider.sampleWithElapsed(2000.0);

    // zram0's io_ticks climbs 2500 ms across a 2000 ms interval, which cannot
    // happen physically but does happen from rounding at both ends. 125%
    // active would be drawn off the top of the graph.
    QCOMPARE(second.size(), 1);
    QVERIFY(qAbs(second.first().activePercent - 100.0) < kEpsilon);
}

void TestProviders::diskCounterResetProducesNoRate()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeBlockDevice(root.path(), QStringLiteral("sda"), 3907029168,
                            true, false));
    QVERIFY(place(root.path(), QStringLiteral("proc-diskstats-t0"),
                  QStringLiteral("proc/diskstats")));

    ProcfsDiskProvider provider(root.path());
    provider.sampleWithElapsed(0.0);

    QVERIFY(place(root.path(), QStringLiteral("proc-diskstats-t1"),
                  QStringLiteral("proc/diskstats")));
    const QVector<DiskSnapshot> second = provider.sampleWithElapsed(2000.0);

    // sda's counters go backwards, as they do for a removable disk that was
    // unplugged and reattached. The interval is skipped rather than wrapped.
    QCOMPARE(second.size(), 1);
    QCOMPARE(second.first().readBytesPerSec, 0.0);
    QCOMPARE(second.first().writeBytesPerSec, 0.0);
    QCOMPARE(second.first().activePercent, 0.0);
}

void TestProviders::diskEnumeratesWholeDevicesOnly()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeBlockDevice(root.path(), QStringLiteral("nvme0n1"), 2000409264,
                            false, false));
    QVERIFY(makeBlockDevice(root.path(), QStringLiteral("sda"), 3907029168,
                            true, false));
    QVERIFY(place(root.path(), QStringLiteral("proc-diskstats-t0"),
                  QStringLiteral("proc/diskstats")));

    ProcfsDiskProvider provider(root.path());
    const QVector<DiskDeviceInfo> devices = provider.devices();

    // /sys/block lists whole devices only; nvme0n1p1 appears in diskstats but
    // must not get a page of its own, because its I/O is already counted in
    // its disk's.
    QCOMPARE(devices.size(), 2);
    QStringList ids;
    for (const DiskDeviceInfo &device : devices) {
        ids.append(device.id);
    }
    ids.sort();
    QCOMPARE(ids, QStringList({QStringLiteral("nvme0n1"), QStringLiteral("sda")}));

    // sizeBytes is sectors * 512, the same unit diskstats uses.
    for (const DiskDeviceInfo &device : devices) {
        if (device.id == QLatin1String("sda")) {
            QCOMPARE(device.sizeBytes, quint64(3907029168) * 512);
            QVERIFY(device.rotational);
        }
    }
}

// --------------------------------------------------------------------- GPU

void TestProviders::gpuDiscoversCardNodesNotConnectors()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeDrmCard(root.path(), QStringLiteral("card0"),
                        QStringLiteral("0000:03:00.0"), QStringLiteral("amdgpu"),
                        QStringLiteral("1002")));
    // Connectors and render nodes live in the same directory. Only the bare
    // cardN entry is a GPU; "card0-DP-1" is one of its outputs.
    QVERIFY(QDir().mkpath(root.path() + QStringLiteral("/sys/class/drm/card0-DP-1")));
    QVERIFY(QDir().mkpath(root.path() + QStringLiteral("/sys/class/drm/card0-HDMI-A-1")));

    DrmGpuProvider provider(root.path());
    const QVector<GpuDeviceInfo> devices = provider.devices();
    QCOMPARE(devices.size(), 1);
    QCOMPARE(devices.first().driver, QStringLiteral("amdgpu"));
    QVERIFY(devices.first().metricsAvailable);
}

void TestProviders::gpuSkipsNonGpuDrivers()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeDrmCard(root.path(), QStringLiteral("card0"),
                        QStringLiteral("0000:03:00.0"), QStringLiteral("amdgpu"),
                        QStringLiteral("1002")));
    // simpledrm is the kernel's framebuffer shim, present before a real
    // driver loads. Listing it would put a phantom card in the sidebar.
    QVERIFY(makeDrmCard(root.path(), QStringLiteral("card1"),
                        QStringLiteral("0000:00:02.0"), QStringLiteral("simpledrm"),
                        QStringLiteral("8086")));

    DrmGpuProvider provider(root.path());
    QCOMPARE(provider.devices().size(), 1);
}

void TestProviders::gpuMarksNvidiaUnmeasurable()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeDrmCard(root.path(), QStringLiteral("card0"),
                        QStringLiteral("0000:01:00.0"), QStringLiteral("nvidia"),
                        QStringLiteral("10de")));

    DrmGpuProvider provider(root.path());
    const QVector<GpuDeviceInfo> devices = provider.devices();

    // The proprietary driver publishes neither utilisation sysfs nodes nor
    // DRM fdinfo keys. The card is still listed, but marked unmeasurable and
    // carrying the reason, so the page explains itself instead of drawing a
    // flat zero.
    QCOMPARE(devices.size(), 1);
    QVERIFY(!devices.first().metricsAvailable);
    QVERIFY(!devices.first().unavailableHint.isEmpty());
}

// ----------------------------------------------------------------- Sensors

void TestProviders::sensorsScalesEachChannelKind()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    // One chip publishing one channel of every family, with values chosen so
    // a wrong divisor cannot coincidentally produce the right answer.
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon0"),
                          QStringLiteral("nct6799"),
                          {{QStringLiteral("temp1_input"), "42500"},    // mC
                           {QStringLiteral("in0_input"), "1225"},       // mV
                           {QStringLiteral("power1_input"), "65500000"}, // uW
                           {QStringLiteral("curr1_input"), "8250"}}));  // mA

    HwmonSensorProvider provider(root.path());
    const QVector<SensorChipSnapshot> snapshots = provider.sample();

    QCOMPARE(readingFor(snapshots, QStringLiteral("hwmon0"), QStringLiteral("temp1")), 42.5);
    QCOMPARE(readingFor(snapshots, QStringLiteral("hwmon0"), QStringLiteral("in0")), 1.225);
    QCOMPARE(readingFor(snapshots, QStringLiteral("hwmon0"), QStringLiteral("power1")), 65.5);
    QCOMPARE(readingFor(snapshots, QStringLiteral("hwmon0"), QStringLiteral("curr1")), 8.25);
}

void TestProviders::sensorsDoesNotScaleFanSpeed()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon0"),
                          QStringLiteral("nct6799"),
                          {{QStringLiteral("fan1_input"), "1200"}}));

    HwmonSensorProvider provider(root.path());

    // The whole point of this case. Every other hwmon family is scaled, so
    // "divide by 1000" looks like the rule; fan speed is already RPM. Getting
    // it wrong turns 1200 RPM into 1.2, which is a number a reader would
    // never question on a chart.
    QCOMPARE(readingFor(provider.sample(), QStringLiteral("hwmon0"),
                        QStringLiteral("fan1")),
             1200.0);
}

void TestProviders::sensorsSynthesizesLabelWhenChipPublishesNone()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon0"),
                          QStringLiteral("spd5118"),
                          {{QStringLiteral("temp1_input"), "46250"}}));
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon1"),
                          QStringLiteral("k10temp"),
                          {{QStringLiteral("temp1_input"), "60125"},
                           {QStringLiteral("temp1_label"), "Tctl"}}));

    HwmonSensorProvider provider(root.path());
    const QVector<SensorChipInfo> chips = provider.chips();

    // Labels are absent far more often than present — on this project's
    // reference machine only nvme, k10temp and amdgpu publish them — so the
    // synthesized name is the common path, and it must never be the bare
    // sysfs id.
    const SensorChipInfo *unlabelled = chipById(chips, QStringLiteral("hwmon0"));
    QVERIFY(unlabelled);
    QCOMPARE(unlabelled->channels.size(), 1);
    QVERIFY(!unlabelled->channels.first().label.isEmpty());
    QVERIFY(unlabelled->channels.first().label != QLatin1String("temp1"));

    const SensorChipInfo *labelled = chipById(chips, QStringLiteral("hwmon1"));
    QVERIFY(labelled);
    QCOMPARE(labelled->channels.first().label, QStringLiteral("Tctl"));
}

void TestProviders::sensorsRejectsImplausibleLimits()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    // Verbatim from this project's reference machine: the NVMe controller
    // publishes a real critical limit on temp1 and the spec's "threshold not
    // implemented" sentinel on temp2 — 65261850 mC, which is exactly
    // 65535.0 K, i.e. 0xFFFF.
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon0"),
                          QStringLiteral("nvme"),
                          {{QStringLiteral("temp1_input"), "44850"},
                           {QStringLiteral("temp1_crit"), "84850"},
                           {QStringLiteral("temp2_input"), "44850"},
                           {QStringLiteral("temp2_max"), "65261850"}}));

    HwmonSensorProvider provider(root.path());
    const SensorChipInfo *chip = chipById(provider.chips(), QStringLiteral("hwmon0"));
    QVERIFY(chip);

    const SensorChannelInfo *real = channelById(*chip, QStringLiteral("temp1"));
    QVERIFY(real);
    QCOMPARE(real->criticalLimit, 84.85);

    // The sentinel must be dropped as firmly as a missing attribute, or the
    // UI renders "65261.9 C" next to a 44 C reading.
    const SensorChannelInfo *sentinel = channelById(*chip, QStringLiteral("temp2"));
    QVERIFY(sentinel);
    QCOMPARE(sentinel->highLimit, -1.0);
}

void TestProviders::sensorsUnreadableChannelIsNotZero()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    // A powered-down Wi-Fi adapter answers ENODATA rather than a number: the
    // attribute is still there, still enumerated, and open() still succeeds —
    // the read just yields nothing. The real card on the reference machine
    // does exactly this. An empty attribute reproduces it as the provider
    // sees it, where deleting the file would instead test the different case
    // of a channel that was never discovered at all.
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon0"),
                          QStringLiteral("iwlwifi_1"),
                          {{QStringLiteral("temp1_input"), "38000"},
                           {QStringLiteral("temp2_input"), ""}}));

    HwmonSensorProvider provider(root.path());

    // The channel must still be discovered, so the UI has a row to draw an
    // em dash into rather than silently omitting the sensor.
    const SensorChipInfo *chip = chipById(provider.chips(), QStringLiteral("hwmon0"));
    QVERIFY(chip);
    QCOMPARE(chip->channels.size(), 2);

    QCOMPARE(readingFor(provider.sample(), QStringLiteral("hwmon0"),
                        QStringLiteral("temp1")),
             38.0);
    // -1, never 0: a fake 0 C would be indistinguishable from a real reading
    // and is the exact failure this project's em-dash rule exists to prevent.
    QCOMPARE(readingFor(provider.sample(), QStringLiteral("hwmon0"),
                        QStringLiteral("temp2")),
             -1.0);
}

void TestProviders::sensorsSkipsChipsWithNoReadableChannel()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon0"),
                          QStringLiteral("k10temp"),
                          {{QStringLiteral("temp1_input"), "60125"}}));
    // A hidpp battery registers a hwmon node and publishes nothing this page
    // can plot. An empty group box would be pure noise.
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon1"),
                          QStringLiteral("hidpp_battery_2"),
                          {{QStringLiteral("uevent"), "DEVTYPE=hwmon"}}));

    HwmonSensorProvider provider(root.path());

    QCOMPARE(provider.chips().size(), 1);
    QCOMPARE(provider.chips().first().name, QStringLiteral("k10temp"));
}

void TestProviders::sensorsNumbersOnlyAmbiguousDisplayNames()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon0"),
                          QStringLiteral("k10temp"),
                          {{QStringLiteral("temp1_input"), "60125"}}));
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon1"),
                          QStringLiteral("spd5118"),
                          {{QStringLiteral("temp1_input"), "46250"}}));
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon2"),
                          QStringLiteral("spd5118"),
                          {{QStringLiteral("temp1_input"), "44500"}}));

    HwmonSensorProvider provider(root.path());
    const QVector<SensorChipInfo> chips = provider.chips();

    // Two DIMMs need telling apart; the single CPU chip does not, and "CPU 1"
    // on a machine with one CPU reads like a bug.
    QCOMPARE(chipById(chips, QStringLiteral("hwmon0"))->displayName, QStringLiteral("CPU"));
    QCOMPARE(chipById(chips, QStringLiteral("hwmon1"))->displayName,
             QStringLiteral("Memory module 1"));
    QCOMPARE(chipById(chips, QStringLiteral("hwmon2"))->displayName,
             QStringLiteral("Memory module 2"));
}

void TestProviders::sensorsIgnoresIntrusionAttribute()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon0"),
                          QStringLiteral("nct6799"),
                          {{QStringLiteral("in0_input"), "1225"},
                           {QStringLiteral("intrusion0_alarm"), "0"},
                           {QStringLiteral("intrusion0_beep"), "0"}}));

    HwmonSensorProvider provider(root.path());
    const SensorChipInfo *chip = chipById(provider.chips(), QStringLiteral("hwmon0"));
    QVERIFY(chip);

    // "intrusion0_alarm" starts with "in" but is a chassis switch, not a
    // voltage rail. It is also not an _input, so a pattern that required
    // only the prefix would still have to be wrong twice to admit it — this
    // pins the digit requirement that keeps it out.
    QCOMPARE(chip->channels.size(), 1);
    QCOMPARE(chip->channels.first().id, QStringLiteral("in0"));
}

void TestProviders::sensorsOrdersChipsNumerically()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    for (int i : {0, 2, 10, 11}) {
        QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon%1").arg(i),
                              QStringLiteral("chip%1").arg(i),
                              {{QStringLiteral("temp1_input"), "40000"}}));
    }

    HwmonSensorProvider provider(root.path());
    QStringList ids;
    for (const SensorChipInfo &chip : provider.chips()) {
        ids.append(chip.id);
    }

    // Directory names sort as strings, which puts hwmon10 second. The kernel's
    // registration order is what anyone cross-checking against `sensors` sees.
    QCOMPARE(ids,
             (QStringList{QStringLiteral("hwmon0"), QStringLiteral("hwmon2"),
                          QStringLiteral("hwmon10"), QStringLiteral("hwmon11")}));
}

void TestProviders::sensorsFallsBackToPowerAverage()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    // Some AMD cards publish only an average. Enumerating on `_input` alone
    // would give this chip no power channel at all.
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon0"),
                          QStringLiteral("amdgpu"),
                          {{QStringLiteral("temp1_input"), "44000"},
                           {QStringLiteral("power1_average"), "23000000"}}));

    HwmonSensorProvider provider(root.path());
    const SensorChipInfo *chip = chipById(provider.chips(), QStringLiteral("hwmon0"));
    QVERIFY(chip);
    QVERIFY(channelById(*chip, QStringLiteral("power1")));
    QCOMPARE(readingFor(provider.sample(), QStringLiteral("hwmon0"),
                        QStringLiteral("power1")),
             23.0);
}

void TestProviders::sensorsRecordsParentDevice()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeHwmonChip(root.path(), QStringLiteral("hwmon0"),
                          QStringLiteral("amdgpu"),
                          {{QStringLiteral("temp1_input"), "44000"}}));
    const QString pciDir =
        root.path() + QStringLiteral("/sys/devices/pci0000:00/0000:0e:00.0");
    QVERIFY(QDir().mkpath(pciDir));
    QVERIFY(QFile::link(pciDir, root.path()
                                    + QStringLiteral("/sys/class/hwmon/hwmon0/device")));

    HwmonSensorProvider provider(root.path());
    const SensorChipInfo *chip = chipById(provider.chips(), QStringLiteral("hwmon0"));
    QVERIFY(chip);
    // The PCI address is what GPU backends identify a card by, so it is the
    // key that stops a hwmon-visible GPU from being listed a second time.
    QCOMPARE(chip->deviceId, QStringLiteral("0000:0e:00.0"));
}

void TestProviders::gpuSensorsListOnlyCardsHwmonCannotSee()
{
    auto gpu = [](const QString &id, const QString &driver) {
        GpuDeviceInfo info;
        info.id = id;
        info.name = QStringLiteral("Card ") + id;
        info.driver = driver;
        info.metricsAvailable = true;
        return info;
    };
    GpuDeviceInfo unmeasurable = gpu(QStringLiteral("0000:02:00.0"),
                                     QStringLiteral("nvidia"));
    unmeasurable.metricsAvailable = false; // nvidia-utils not installed

    const QVector<GpuDeviceInfo> gpus = {
        gpu(QStringLiteral("0000:01:00.0"), QStringLiteral("nvidia 610.57.04")),
        unmeasurable,
        gpu(QStringLiteral("0000:0e:00.0"), QStringLiteral("amdgpu")),
        // An NVIDIA card that does have a hwmon node, as nouveau would give.
        gpu(QStringLiteral("0000:03:00.0"), QStringLiteral("nvidia")),
    };
    SensorChipInfo hwmonAmd;
    hwmonAmd.id = QStringLiteral("hwmon5");
    hwmonAmd.deviceId = QStringLiteral("0000:0e:00.0");
    SensorChipInfo hwmonNouveau;
    hwmonNouveau.id = QStringLiteral("hwmon6");
    hwmonNouveau.deviceId = QStringLiteral("0000:03:00.0");

    const QVector<SensorChipInfo> chips =
        gpusensors::chips(gpus, {hwmonAmd, hwmonNouveau});

    QCOMPARE(chips.size(), 1);
    QCOMPARE(chips.first().deviceId, QStringLiteral("0000:01:00.0"));
    // Must not collide with an hwmon node id.
    QVERIFY(!chips.first().id.startsWith(QLatin1String("hwmon")));
    QVERIFY(channelById(chips.first(), QStringLiteral("temp1")));
}

void TestProviders::gpuSensorsKeepMeasuredZeroDistinctFromUnknown()
{
    GpuDeviceInfo info;
    info.id = QStringLiteral("0000:01:00.0");
    info.name = QStringLiteral("RTX");
    info.driver = QStringLiteral("nvidia");
    info.metricsAvailable = true;
    const QVector<SensorChipInfo> chips = gpusensors::chips({info}, {});
    QCOMPARE(chips.size(), 1);
    const QString chipId = chips.first().id;

    GpuSnapshot snapshot;
    snapshot.id = info.id;
    snapshot.temperatureC = 46.0;
    snapshot.powerWatts = 36.2;
    snapshot.fanPercent = 0.0; // fans stopped at idle: a real reading

    const QVector<SensorChipSnapshot> live = gpusensors::snapshots({snapshot}, chips);
    QCOMPARE(readingFor(live, chipId, QStringLiteral("temp1")), 46.0);
    QCOMPARE(readingFor(live, chipId, QStringLiteral("power1")), 36.2);
    QCOMPARE(readingFor(live, chipId, QStringLiteral("fan1")), 0.0);

    // No snapshot for the card yet (nvtop lags a tick): every channel is
    // "unreadable", never a zero that would read as a measurement.
    const QVector<SensorChipSnapshot> empty = gpusensors::snapshots({}, chips);
    QCOMPARE(readingFor(empty, chipId, QStringLiteral("temp1")), -1.0);
    QCOMPARE(readingFor(empty, chipId, QStringLiteral("fan1")), -1.0);
}

// ------------------------------------------------------------------- nvtop

namespace {

QByteArray readFixture(const QString &name)
{
    QFile file(fixturePath(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

GpuDeviceInfo drmCard(const QString &id, const QString &driver, const QString &name)
{
    GpuDeviceInfo info;
    info.id = id;
    info.driver = driver;
    info.name = name;
    return info;
}

} // namespace

void TestProviders::nvtopParsesDeviceReadings()
{
    QVector<nvtop::Device> devices;
    QVERIFY(nvtop::parse(readFixture(QStringLiteral("nvtop-snapshot.json")), devices));
    QCOMPARE(devices.size(), 2);

    const nvtop::Device &nvidia = devices.at(0);
    QCOMPARE(nvidia.name, QStringLiteral("NVIDIA GeForce RTX 3090 Ti"));
    QVERIFY(nvidia.snapshot.id.isEmpty()); // assigned by matching, not parsing
    QCOMPARE(nvidia.snapshot.busyPercent, 62.0);
    // Encode 0%, decode 7%: the video figure is the busier block.
    QCOMPARE(nvidia.snapshot.videoPercent, 7.0);
    QCOMPARE(nvidia.snapshot.memTotalBytes, quint64(25757220864ull));
    QCOMPARE(nvidia.snapshot.memUsedBytes, quint64(2311716864ull));
    QCOMPARE(nvidia.snapshot.temperatureC, 43.0);
    QCOMPARE(nvidia.snapshot.powerWatts, 74.0);
    QCOMPARE(nvidia.snapshot.clockMhz, 1155.0);
    QCOMPARE(nvidia.snapshot.fanPercent, 52.0);

    QCOMPARE(nvidia.processes.size(), 3);
    QCOMPARE(nvidia.processes.value(4242).graphicsPercent, 35.0);
    QCOMPARE(nvidia.processes.value(4242).videoPercent, 7.0);
}

void TestProviders::nvtopKeepsMeasuredZeroDistinctFromNull()
{
    QVector<nvtop::Device> devices;
    QVERIFY(nvtop::parse(readFixture(QStringLiteral("nvtop-snapshot.json")), devices));

    // "0%" is a reading; null is the absence of one.
    const nvtop::Device &amd = devices.at(1);
    QCOMPARE(amd.snapshot.busyPercent, 0.0);
    QCOMPARE(amd.snapshot.videoPercent, -1.0);
    QCOMPARE(amd.snapshot.powerWatts, -1.0);
    QCOMPARE(amd.snapshot.fanPercent, -1.0);
    QCOMPARE(amd.snapshot.temperatureC, 41.0);

    const QHash<int, GpuProcessUsage> &processes = devices.at(0).processes;
    QCOMPARE(processes.value(1350).graphicsPercent, 0.0);
    QCOMPARE(processes.value(1350).videoPercent, 0.0);
    QCOMPARE(processes.value(5000).graphicsPercent, -1.0);
    QCOMPARE(processes.value(5000).videoPercent, -1.0);
}

void TestProviders::nvtopSurvivesUnescapedCommandLine()
{
    // The fixture's pid 4242 has a command line with raw quotes and a
    // backslash, which is not valid JSON. Parsing it at all is the test.
    const QByteArray raw = readFixture(QStringLiteral("nvtop-snapshot.json"));
    QVERIFY(raw.contains("\"quoted \\ name\""));
    QVector<nvtop::Device> devices;
    QVERIFY(nvtop::parse(raw, devices));
    QVERIFY(devices.at(0).processes.contains(4242));
}

void TestProviders::nvtopRejectsNonJsonOutput()
{
    QVector<nvtop::Device> devices;
    QVERIFY(!nvtop::parse("No GPU to monitor.\n", devices));
    QVERIFY(!nvtop::parse("{\"device_name\": \"x\"}", devices));
    QVERIFY(nvtop::parse("[\n]\n", devices));
    QVERIFY(devices.isEmpty());
}

void TestProviders::nvtopSplitsStreamedDocuments()
{
    QByteArray buffer = "[\n  {\n   \"gpu_util\": \"1%\"\n  }\n]\n"
                        "[\n  {\n   \"gpu_util\": \"2%\",\n   \"processes\" : [\n   ]\n  }\n]\n"
                        "[\n  {\n   \"gpu_";
    const QVector<QByteArray> documents = nvtop::takeDocuments(buffer);
    QCOMPARE(documents.size(), 2);
    // The nested, indented "]" closes the process list, not the document.
    QVERIFY(documents.at(1).contains("\"processes\""));
    QVector<nvtop::Device> devices;
    QVERIFY(nvtop::parse(documents.at(1), devices));
    QCOMPARE(devices.first().snapshot.busyPercent, 2.0);
    // The partial third array waits for the rest of its bytes.
    QCOMPARE(buffer, QByteArray("[\n  {\n   \"gpu_"));
}

void TestProviders::nvtopMatchesByVendorBeforeOrder()
{
    // pci.ids names share almost nothing with marketing names, and the DRM
    // list puts the iGPU first here. Vendor has to decide.
    const QVector<GpuDeviceInfo> drm = {
        drmCard(QStringLiteral("0000:0e:00.0"), QStringLiteral("amdgpu"),
                QStringLiteral("Raphael")),
        drmCard(QStringLiteral("0000:01:00.0"), QStringLiteral("nvidia"),
                QStringLiteral("GA102 [GeForce RTX 3090 Ti]")),
    };
    const QVector<QString> ids = nvtop::matchDevices(
        {QStringLiteral("NVIDIA GeForce RTX 3090 Ti"), QStringLiteral("AMD Radeon Graphics")},
        drm);
    QCOMPARE(ids, (QVector<QString>{QStringLiteral("0000:01:00.0"),
                                    QStringLiteral("0000:0e:00.0")}));
}

void TestProviders::nvtopMatchesIdenticalCardsInOrder()
{
    const QVector<GpuDeviceInfo> drm = {
        drmCard(QStringLiteral("0000:01:00.0"), QStringLiteral("nvidia"),
                QStringLiteral("AD102 [GeForce RTX 4090]")),
        drmCard(QStringLiteral("0000:02:00.0"), QStringLiteral("nvidia"),
                QStringLiteral("AD102 [GeForce RTX 4090]")),
    };
    const QString name = QStringLiteral("NVIDIA GeForce RTX 4090");
    QCOMPARE(nvtop::matchDevices({name, name}, drm),
             (QVector<QString>{QStringLiteral("0000:01:00.0"),
                               QStringLiteral("0000:02:00.0")}));

    // Fewer nvtop devices than DRM cards: the first matching card is taken
    // and the rest are left to the DRM backend.
    QCOMPARE(nvtop::matchDevices({name}, drm),
             (QVector<QString>{QStringLiteral("0000:01:00.0")}));
}

void TestProviders::nvtopLeavesUnseenCardsUnmatched()
{
    // An NVIDIA card with no DRM node (no modeset) has nothing to pair with;
    // it must not be glued onto the AMD card instead.
    const QVector<GpuDeviceInfo> drm = {
        drmCard(QStringLiteral("0000:0e:00.0"), QStringLiteral("amdgpu"),
                QStringLiteral("Raphael")),
    };
    QCOMPARE(nvtop::matchDevices({QStringLiteral("NVIDIA GeForce RTX 3090 Ti")}, drm),
             (QVector<QString>{QString()}));
}

void TestProviders::nvtopUnknownVendorCannotTakeAConfirmedCard()
{
    // Listed first, the unrecognised device would take the NVIDIA card in a
    // single greedy pass, and the real NVIDIA device would be left over.
    const QVector<GpuDeviceInfo> drm = {
        drmCard(QStringLiteral("0000:01:00.0"), QStringLiteral("nvidia"),
                QStringLiteral("GA102 [GeForce RTX 3090 Ti]")),
        drmCard(QStringLiteral("0000:00:02.0"), QStringLiteral("i915"),
                QStringLiteral("Alder Lake-S GT1")),
    };
    QCOMPARE(nvtop::matchDevices({QStringLiteral("Mystery Accelerator"),
                                  QStringLiteral("NVIDIA GeForce RTX 3090 Ti")},
                                 drm),
             (QVector<QString>{QStringLiteral("0000:00:02.0"),
                               QStringLiteral("0000:01:00.0")}));
}

void TestProviders::nvtopSurvivesCommandLineAsLastField()
{
    // Blanking the value rather than dropping the line keeps the comma
    // structure intact wherever nvtop prints the field.
    const QByteArray json = "[\n  {\n   \"gpu_util\": \"5%\",\n   \"processes\" : [\n"
                            "     {\n       \"pid\": \"7\",\n       \"gpu_usage\": \"3%\",\n"
                            "       \"cmdline\": \"a \"b\" c\"\n     }\n   ]\n  }\n]\n";
    QVector<nvtop::Device> devices;
    QVERIFY(nvtop::parse(json, devices));
    QCOMPARE(devices.first().processes.value(7).graphicsPercent, 3.0);
}

void TestProviders::nvtopParsesFormatVersion1()
{
    // nvtop 4: an object around the device array, plain numbers in SI base
    // units, and no key at all for what was not measured.
    QVector<nvtop::Device> devices;
    QVERIFY(nvtop::parse(readFixture(QStringLiteral("nvtop-snapshot-v4.json")), devices));
    QCOMPARE(devices.size(), 2);

    const nvtop::Device &nvidia = devices.at(0);
    QCOMPARE(nvidia.name, QStringLiteral("NVIDIA GeForce RTX 3090 Ti"));
    QCOMPARE(nvidia.pci, QStringLiteral("0000:01:00.0"));
    QVERIFY(nvidia.snapshot.id.isEmpty());
    QCOMPARE(nvidia.snapshot.busyPercent, 62.0);
    QCOMPARE(nvidia.snapshot.videoPercent, 7.0);
    QCOMPARE(nvidia.snapshot.memTotalBytes, quint64(25757220864ull));
    QCOMPARE(nvidia.snapshot.memUsedBytes, quint64(2311716864ull));
    QCOMPARE(nvidia.snapshot.temperatureC, 43.0);  // 316150 mK
    QCOMPARE(nvidia.snapshot.powerWatts, 74.25);   // 74250 mW
    QCOMPARE(nvidia.snapshot.clockMhz, 1155.0);    // 1155000000 Hz
    QCOMPARE(nvidia.snapshot.fanPercent, 52.0);

    // Pids are numbers here, where nvtop 3 printed strings.
    QCOMPARE(nvidia.processes.size(), 3);
    QCOMPARE(nvidia.processes.value(1350).graphicsPercent, 0.0);
    QCOMPARE(nvidia.processes.value(4242).graphicsPercent, 35.0);
    QCOMPARE(nvidia.processes.value(4242).videoPercent, 7.0);
    QCOMPARE(nvidia.processes.value(4242).memoryBytes, qint64(316248064));
    // Absent keys are unknown, not zero.
    QCOMPARE(nvidia.processes.value(5000).graphicsPercent, -1.0);
    QCOMPARE(nvidia.processes.value(5000).videoPercent, -1.0);
    QCOMPARE(nvidia.processes.value(5000).memoryBytes, qint64(1048576));

    const nvtop::Device &amd = devices.at(1);
    QCOMPARE(amd.pci, QStringLiteral("0000:0e:00.0")); // lower-cased, as sysfs has it
    QCOMPARE(amd.snapshot.busyPercent, 0.0);
    QCOMPARE(amd.snapshot.temperatureC, 41.0);
    QCOMPARE(amd.snapshot.clockMhz, 600.0);
    QCOMPARE(amd.snapshot.powerWatts, -1.0);
    QCOMPARE(amd.snapshot.fanPercent, -1.0);
    // One engine does both, so nvtop prints one "encode_decode".
    QCOMPARE(amd.snapshot.videoPercent, 12.0);
    QCOMPARE(amd.processes.value(1350).videoPercent, 3.0);
}

void TestProviders::nvtopRejectsUnknownFormatVersion()
{
    QVector<nvtop::Device> devices;
    QVERIFY(nvtop::parse("{\"nvtop_snapshot_format_version\": 1, \"devices\": []}", devices));
    QVERIFY(devices.isEmpty());
    // A later version may have changed what a value means.
    QVERIFY(!nvtop::parse("{\"nvtop_snapshot_format_version\": 2, \"devices\": []}", devices));
    QVERIFY(!nvtop::parse("{\"devices\": []}", devices));
    QVERIFY(!nvtop::parse("{\"nvtop_snapshot_format_version\": 1}", devices));
}

void TestProviders::nvtopSplitsRecordSequence()
{
    // The bytes `nvtop -l` writes from version 4 on: a record separator
    // either side of every snapshot, so a pair of them between two.
    const QByteArray record = readFixture(QStringLiteral("nvtop-snapshot-v4.json"));
    QVERIFY(record.endsWith("\n}\n"));
    const QByteArray half = record.left(record.size() / 2);

    QByteArray buffer = "\x1e" + record + "\x1e\x1e" + record + "\x1e\x1e" + half;
    QVector<QByteArray> documents = nvtop::takeDocuments(buffer);
    QCOMPARE(documents.size(), 2);
    QVector<nvtop::Device> devices;
    QVERIFY(nvtop::parse(documents.at(1), devices));
    QCOMPARE(devices.size(), 2);
    // The partial third record waits for the rest of its bytes.
    QCOMPARE(buffer, QByteArray("\x1e") + half);
    QVERIFY(nvtop::takeDocuments(buffer).isEmpty());

    buffer += record.mid(half.size());
    buffer += '\x1e';
    documents = nvtop::takeDocuments(buffer);
    QCOMPARE(documents.size(), 1);
    QVERIFY(nvtop::parse(documents.first(), devices));
    QCOMPARE(devices.first().snapshot.busyPercent, 62.0);
    // What is left is only the separator that closed it.
    QVERIFY(nvtop::takeDocuments(buffer).isEmpty());
    QCOMPARE(buffer, QByteArray("\x1e"));

    // RFC 7464 proper ends a record with its line feed alone. Such a record
    // is taken as soon as it is whole, not a refresh period later.
    buffer = "\x1e" + record;
    QCOMPARE(nvtop::takeDocuments(buffer).size(), 1);
    QVERIFY(buffer.isEmpty());

    // Whatever precedes the first separator belongs to no record.
    buffer = "noise\n\x1e" + record + "\x1e";
    QCOMPARE(nvtop::takeDocuments(buffer).size(), 1);
}

void TestProviders::nvtopMatchesByPciAddress()
{
    const QString name = QStringLiteral("NVIDIA GeForce RTX 4090");
    const QVector<GpuDeviceInfo> twins = {
        drmCard(QStringLiteral("0000:01:00.0"), QStringLiteral("nvidia"),
                QStringLiteral("AD102 [GeForce RTX 4090]")),
        drmCard(QStringLiteral("0000:02:00.0"), QStringLiteral("nvidia"),
                QStringLiteral("AD102 [GeForce RTX 4090]")),
    };
    // nvtop lists the second card first. By name the two are
    // indistinguishable and would be paired in listing order; the address
    // settles it.
    QCOMPARE(nvtop::matchDevices({name, name}, twins,
                                 {QStringLiteral("0000:02:00.0"), QStringLiteral("0000:01:00.0")}),
             (QVector<QString>{QStringLiteral("0000:02:00.0"),
                               QStringLiteral("0000:01:00.0")}));

    // One device with an address, one without: the address is honoured
    // first, so the other cannot take that card by name.
    QCOMPARE(nvtop::matchDevices({name, name}, twins, {QString(), QStringLiteral("0000:01:00.0")}),
             (QVector<QString>{QStringLiteral("0000:02:00.0"),
                               QStringLiteral("0000:01:00.0")}));

    // A card the DRM backend does not list keeps its own address as its id,
    // and is not glued onto another vendor's card.
    const QVector<GpuDeviceInfo> amdOnly = {
        drmCard(QStringLiteral("0000:0e:00.0"), QStringLiteral("amdgpu"),
                QStringLiteral("Raphael")),
    };
    QCOMPARE(nvtop::matchDevices({QStringLiteral("NVIDIA GeForce RTX 3090 Ti")}, amdOnly,
                                 {QStringLiteral("0000:01:00.0")}),
             (QVector<QString>{QStringLiteral("0000:01:00.0")}));
}

// ------------------------------------------------------------ process names

void TestProviders::processNameCompletesWhatTheKernelCut_data()
{
    QTest::addColumn<QByteArray>("comm");
    QTest::addColumn<QByteArray>("cmdline");
    QTest::addColumn<QString>("exe");
    QTest::addColumn<QString>("expected");

    const auto args = [](std::initializer_list<const char *> list) {
        QByteArray cmdline;
        for (const char *argument : list) {
            cmdline += argument;
            cmdline += '\0';
        }
        return cmdline;
    };

    QTest::newRow("from the exe")
        << QByteArray("fossilize_repla") << args({"fossilize_replay", "--shm-fd", "12"})
        << QStringLiteral("/usr/bin/fossilize_replay") << QStringLiteral("fossilize_replay");
    // Another user's process: no exe to read, and a name with spaces.
    QTest::newRow("from argv[0], with spaces")
        << QByteArray("Plex Media Serv") << args({"/usr/lib/plexmediaserver/Plex Media Server"})
        << QString() << QStringLiteral("Plex Media Server");
    QTest::newRow("from argv[0], more arguments after it")
        << QByteArray("Plex Tuner Serv")
        << args({"/usr/lib/plexmediaserver/Plex Tuner Service", "/usr/lib/plexmediaserver/Resources"})
        << QString() << QStringLiteral("Plex Tuner Service");
    // A rewritten title is one line, and only its first word is the name.
    QTest::newRow("title in place of the arguments")
        << QByteArray("systemd-userwor") << args({"systemd-userwork: waiting..."})
        << QString() << QStringLiteral("systemd-userwork");
    QTest::newRow("arguments joined into one line")
        << QByteArray("chromium-browse")
        << QByteArray("/usr/lib/chromium/chromium-browser --type=renderer --dir=/tmp/x")
        << QString() << QStringLiteral("chromium-browser");
    QTest::newRow("exe replaced on disk")
        << QByteArray("xdg-desktop-por") << args({"/usr/lib/xdg-desktop-portal"})
        << QStringLiteral("/usr/lib/xdg-desktop-portal (deleted)")
        << QStringLiteral("xdg-desktop-portal");
    // The kernel names a script after its file; argv[0] is the interpreter.
    QTest::newRow("script behind an interpreter")
        << QByteArray("a-long-script-n") << args({"/bin/sh", "-e", "/opt/tools/a-long-script-name.sh"})
        << QStringLiteral("/usr/bin/dash") << QStringLiteral("a-long-script-name.sh");
    QTest::newRow("Windows path under Wine")
        << QByteArray("LongGameName-Wi")
        << args({"C:\\Program Files\\Game\\LongGameName-Win64-Shipping.exe"})
        << QStringLiteral("/usr/bin/wine64-preloader")
        << QStringLiteral("LongGameName-Win64-Shipping.exe");

    // Android cuts differently, and Waydroid's processes are in /proc too.
    QTest::newRow("Android app, the end of the package name")
        << QByteArray("gle.android.gms") << args({"com.google.android.gms", "", ""})
        << QString() << QStringLiteral("com.google.android.gms");
    QTest::newRow("Android app, with a process suffix")
        << QByteArray("chbox:googleapp")
        << args({"com.google.android.googlequicksearchbox:googleapp"})
        << QStringLiteral("/system/bin/app_process64")
        << QStringLiteral("com.google.android.googlequicksearchbox:googleapp");
    QTest::newRow("Android HAL, the middle of the file name")
        << QByteArray("allocator@4.0-s")
        << args({"/vendor/bin/hw/android.hardware.graphics.allocator@4.0-service.minigbm"})
        << QString()
        << QStringLiteral("android.hardware.graphics.allocator@4.0-service.minigbm");

    // Names that must be left alone.
    QTest::newRow("exactly 15 bytes, nothing cut")
        << QByteArray("systemd-userdbd") << args({"/usr/lib/systemd/systemd-userdbd"})
        << QString() << QStringLiteral("systemd-userdbd");
    // The whole name is there to read, so a longer argument continues nothing.
    QTest::newRow("exactly 15 bytes, and an argument that starts the same")
        << QByteArray("fifteen-letters")
        << args({"/usr/bin/fifteen-letters", "/etc/fifteen-letters.conf"})
        << QStringLiteral("/usr/bin/fifteen-letters") << QStringLiteral("fifteen-letters");
    QTest::newRow("a name the process gave itself")
        << QByteArray("Isolated Web Co") << args({"/usr/lib/firefox/firefox", "-contentproc"})
        << QStringLiteral("/usr/lib/firefox/firefox") << QStringLiteral("Isolated Web Co");
    QTest::newRow("a short name is never extended")
        << QByteArray("bash") << args({"/usr/bin/bash-with-a-long-suffix"})
        << QStringLiteral("/usr/bin/bash-with-a-long-suffix") << QStringLiteral("bash");
    QTest::newRow("kernel thread, nothing to read")
        << QByteArray("kworker/R-netns") << QByteArray() << QString()
        << QStringLiteral("kworker/R-netns");
}

void TestProviders::processNameCompletesWhatTheKernelCut()
{
    QFETCH(QByteArray, comm);
    QFETCH(QByteArray, cmdline);
    QFETCH(QString, exe);
    QFETCH(QString, expected);
    QCOMPARE(processname::full(comm, processname::candidates(cmdline, exe)), expected);
}

void TestProviders::gpuOverlayPrefersPrimaryFieldByField()
{
    GpuSnapshot nvtopReading;
    nvtopReading.id = QStringLiteral("0000:0e:00.0");
    nvtopReading.busyPercent = 0.0;  // measured idle
    nvtopReading.videoPercent = -1.0; // unknown to nvtop
    nvtopReading.temperatureC = 41.0;

    GpuSnapshot drmReading;
    drmReading.id = nvtopReading.id;
    drmReading.busyPercent = 30.0;
    drmReading.videoPercent = 12.0;
    drmReading.temperatureC = 99.0;
    drmReading.powerWatts = 15.0;
    drmReading.memTotalBytes = 1024;
    drmReading.memUsedBytes = 512;

    const GpuSnapshot merged = gpumerge::overlay(nvtopReading, drmReading);
    QCOMPARE(merged.busyPercent, 0.0); // a real zero is not a gap
    QCOMPARE(merged.videoPercent, 12.0);
    QCOMPARE(merged.temperatureC, 41.0);
    QCOMPARE(merged.powerWatts, 15.0);
    QCOMPARE(merged.memTotalBytes, quint64(1024));
    QCOMPARE(merged.memUsedBytes, quint64(512));
}

void TestProviders::gpuMergedDevicesKeepDrmOrder()
{
    GpuDeviceInfo drmNvidia = drmCard(QStringLiteral("0000:01:00.0"),
                                      QStringLiteral("nvidia"), QStringLiteral("GA102"));
    drmNvidia.metricsAvailable = false;
    const QVector<GpuDeviceInfo> drm = {
        drmCard(QStringLiteral("0000:0e:00.0"), QStringLiteral("amdgpu"),
                QStringLiteral("Raphael")),
        drmNvidia,
    };

    GpuDeviceInfo nvtopNvidia = drmCard(QStringLiteral("0000:01:00.0"),
                                        QStringLiteral("nvidia"),
                                        QStringLiteral("NVIDIA GeForce RTX 3090 Ti"));
    nvtopNvidia.metricsAvailable = true;
    GpuDeviceInfo orphan = drmCard(QStringLiteral("nvtop:1"), QStringLiteral("nvidia"),
                                   QStringLiteral("NVIDIA T400"));

    const QVector<GpuDeviceInfo> merged = gpumerge::devices(drm, {nvtopNvidia, orphan});
    QCOMPARE(merged.size(), 3);
    QCOMPARE(merged.at(0).name, QStringLiteral("Raphael"));
    QCOMPARE(merged.at(1).name, QStringLiteral("NVIDIA GeForce RTX 3090 Ti"));
    QVERIFY(merged.at(1).metricsAvailable);
    QCOMPARE(merged.at(2).id, QStringLiteral("nvtop:1"));
}

// --------------------------------------------------------------------- Apps

namespace {

// A .desktop file under <root>/<dir>/applications.
bool writeDesktop(const QString &dir, const QString &id, const QByteArray &body)
{
    return writeFile(dir + QLatin1Char('/') + id + QStringLiteral(".desktop"),
                     "[Desktop Entry]\nType=Application\n" + body);
}

ProcessInfo process(int pid, int ppid, const QString &exe, const QString &unit,
                    quint64 startTicks = 100, uint uid = 1000)
{
    ProcessInfo p;
    p.pid = pid;
    p.ppid = ppid;
    p.uid = uid;
    p.exe = exe;
    p.name = QFileInfo(exe).fileName();
    p.command = exe;
    p.cgroupUnit = unit;
    p.startTicks = startTicks;
    return p;
}

// The applications directory the app tests share: firefox, vesktop, the
// three foot entries, and entries that must never become apps.
QStringList seedApplications(const QString &root)
{
    const QString user = root + QStringLiteral("/home/applications");
    const QString system = root + QStringLiteral("/usr/applications");
    writeDesktop(system, QStringLiteral("firefox"),
                 "Name=Firefox\nIcon=firefox\nExec=/usr/lib/firefox/firefox %u\n");
    writeDesktop(system, QStringLiteral("vesktop"), "Name=Vesktop\nIcon=vesktop\nExec=vesktop\n");
    writeDesktop(system, QStringLiteral("foot"), "Name=Foot\nIcon=foot\nExec=foot\n");
    writeDesktop(system, QStringLiteral("foot-server"),
                 "Name=Foot Server\nIcon=foot\nExec=foot --server\n");
    writeDesktop(system, QStringLiteral("imv"), "Name=imv\nExec=imv %F\n");
    writeDesktop(system, QStringLiteral("htop"), "Name=Htop\nTerminal=true\nExec=htop\n");
    writeDesktop(system, QStringLiteral("shell"), "Name=Shell\nNoDisplay=true\nExec=myshell\n");
    writeDesktop(system, QStringLiteral("tool"), "Name=Tool\nExec=python3 /opt/tool.py\n");
    // A user entry shadows the system one with the same ID.
    writeDesktop(user, QStringLiteral("firefox"),
                 "Name=My Firefox\nIcon=firefox\nExec=/usr/lib/firefox/firefox %u\n");
    return {user, system};
}

} // namespace

void TestProviders::appsParseApplicationUnits()
{
    // Unit names as they appear on a real Hyprland session.
    QCOMPARE(apps::unitApplicationIds(QStringLiteral("app-vesktop-1459.scope")),
             QStringList{QStringLiteral("vesktop")});
    QCOMPARE(apps::unitApplicationIds(QStringLiteral("app-vesktop@autostart.service")),
             QStringList{QStringLiteral("vesktop")});
    QCOMPARE(apps::unitApplicationIds(QStringLiteral("app-com.anthropic.Claude-61763.scope")),
             QStringList{QStringLiteral("com.anthropic.Claude")});
    QCOMPARE(apps::unitApplicationIds(
                 QStringLiteral("app-limine\\x2dsnapper\\x2dnotify@autostart.service")),
             QStringList{QStringLiteral("limine-snapper-notify")});
    // A launcher prefix cannot be told apart from the ID, so both are offered.
    QCOMPARE(apps::unitApplicationIds(QStringLiteral("app-gnome-org.gnome.Nautilus-1234.scope")),
             (QStringList{QStringLiteral("gnome-org.gnome.Nautilus"),
                          QStringLiteral("org.gnome.Nautilus")}));
    // Not application units: the compositor's service holds Firefox too.
    QVERIFY(apps::unitApplicationIds(QStringLiteral("wayland-wm@hyprland.desktop.service")).isEmpty());
    QVERIFY(apps::unitApplicationIds(QStringLiteral("foot-server.service")).isEmpty());
    QVERIFY(apps::unitApplicationIds(QStringLiteral("app.slice")).isEmpty());
    QVERIFY(apps::unitApplicationIds(QStringLiteral("app-graphical.slice")).isEmpty());
    QVERIFY(apps::unitApplicationIds(QString()).isEmpty());
}

void TestProviders::appsIndexSkipsEntriesThatAreNotOpenApps()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const apps::DesktopIndex index = apps::DesktopIndex::load(seedApplications(root.path()));

    const apps::DesktopEntry *firefox = index.byExecutable(QStringLiteral("firefox"));
    QVERIFY(firefox);
    QCOMPARE(firefox->name, QStringLiteral("My Firefox")); // the user's copy wins
    // foot.desktop, not foot-server.desktop, though both run "foot".
    QCOMPARE(index.byExecutable(QStringLiteral("foot"))->id, QStringLiteral("foot"));
    QCOMPARE(index.byExecutable(QStringLiteral("imv"))->id, QStringLiteral("imv"));
    QVERIFY(!index.byExecutable(QStringLiteral("htop")));    // Terminal=true
    QVERIFY(!index.byExecutable(QStringLiteral("myshell"))); // NoDisplay=true
    QVERIFY(!index.byExecutable(QStringLiteral("python3"))); // a launcher
    QCOMPARE(index.byId(QStringLiteral("VESKTOP"))->id, QStringLiteral("vesktop"));
}

void TestProviders::appsAssignFollowsUnitsThenParents()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const apps::DesktopIndex index = apps::DesktopIndex::load(seedApplications(root.path()));

    const QString wm = QStringLiteral("wayland-wm@hyprland.desktop.service");
    QVector<ProcessInfo> processes = {
        process(1259, 1, QStringLiteral("/usr/lib/systemd/systemd"), QStringLiteral("init.scope"), 10),
        process(1350, 1341, QStringLiteral("/usr/bin/Hyprland"), wm, 20),
        process(1459, 1259, QStringLiteral("/usr/lib/vesktop/vesktop"),
                QStringLiteral("app-vesktop-1459.scope"), 30),
        process(1461, 1259, QStringLiteral("/usr/bin/foot"), QStringLiteral("foot-server.service"), 31),
        process(1500, 1461, QStringLiteral("/usr/bin/bash"), QStringLiteral("foot-server.service"), 40),
        process(1501, 1500, QStringLiteral("/usr/bin/imv"), QStringLiteral("foot-server.service"), 41),
        process(1600, 1259, QStringLiteral("/usr/bin/pipewire"), QStringLiteral("pipewire.service"), 32),
        // vesktop's helpers live in a second unit with the same ID.
        process(1622, 1459, QStringLiteral("/usr/lib/vesktop/vesktop"),
                QStringLiteral("app-vesktop@autostart.service"), 50),
        process(3111, 1350, QStringLiteral("/usr/lib/firefox/firefox"), wm, 60),
        process(3200, 3111, QStringLiteral("/usr/lib/firefox/firefox"), wm, 70),
        process(4000, 1259, QStringLiteral("/opt/mystery/bin"), QStringLiteral("app-mystery-4000.scope"), 80),
    };
    apps::assign(processes, index, 1000);

    QHash<int, ProcessInfo> byPid;
    for (const ProcessInfo &p : std::as_const(processes)) {
        byPid.insert(p.pid, p);
    }
    // Not applications: the session manager, the compositor, a service.
    QVERIFY(byPid.value(1259).appId.isEmpty());
    QVERIFY(byPid.value(1350).appId.isEmpty());
    QVERIFY(byPid.value(1600).appId.isEmpty());
    // Firefox shares the compositor's unit, so it is found by its exe, and
    // its content process follows its parent.
    QCOMPARE(byPid.value(3111).appId, QStringLiteral("firefox"));
    QCOMPARE(byPid.value(3111).appName, QStringLiteral("My Firefox"));
    QCOMPARE(byPid.value(3200).appId, QStringLiteral("firefox"));
    // vesktop by its unit, across both of its units.
    QCOMPARE(byPid.value(1459).appId, QStringLiteral("vesktop"));
    QCOMPARE(byPid.value(1622).appId, QStringLiteral("vesktop"));
    // The terminal keeps its shell and what runs in it, even a program with
    // a visible entry of its own.
    QCOMPARE(byPid.value(1461).appId, QStringLiteral("foot"));
    QCOMPARE(byPid.value(1500).appId, QStringLiteral("foot"));
    QCOMPARE(byPid.value(1501).appId, QStringLiteral("foot"));
    // An app unit with no entry behind it is named after its ID.
    QCOMPARE(byPid.value(4000).appId, QStringLiteral("mystery"));
    QCOMPARE(byPid.value(4000).appName, QStringLiteral("mystery"));

    // One root per application: the member whose parent is outside it.
    QSet<int> roots;
    for (const ProcessInfo &p : std::as_const(processes)) {
        if (p.isAppRoot) {
            roots.insert(p.pid);
        }
    }
    QCOMPARE(roots, (QSet<int>{3111, 1459, 1461, 4000}));
}

void TestProviders::appsIgnoreOtherUsersAndKernelThreads()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const apps::DesktopIndex index = apps::DesktopIndex::load(seedApplications(root.path()));

    ProcessInfo kernel = process(2, 0, QString(), QString());
    kernel.isKernelThread = true;
    kernel.name = QStringLiteral("firefox"); // a matching name changes nothing
    QVector<ProcessInfo> processes = {
        kernel,
        process(700, 1, QStringLiteral("/usr/lib/firefox/firefox"),
                QStringLiteral("app-firefox-700.scope"), 10, 0),
    };
    apps::assign(processes, index, 1000);
    QVERIFY(processes.at(0).appId.isEmpty());
    QVERIFY(processes.at(1).appId.isEmpty());
    QVERIFY(!processes.at(1).isAppRoot);
}

void TestProviders::nvtopParsesProcessGpuMemory()
{
    QVector<nvtop::Device> devices;
    QVERIFY(nvtop::parse(readFixture(QStringLiteral("nvtop-snapshot.json")), devices));
    QCOMPARE(devices.size(), 2);
    // The same process holds memory on both cards; each card reports its own.
    QCOMPARE(devices.at(0).processes.value(4242).memoryBytes, qint64(316248064));
    QCOMPARE(devices.at(1).processes.value(4242).memoryBytes, qint64(4096));

    // Merged across cards, the memory adds up rather than being dropped.
    const QHash<int, GpuProcessUsage> merged = nvtop::mergeProcesses(devices, devices.size());
    QCOMPARE(merged.value(4242).memoryBytes, qint64(316248064 + 4096));
    QCOMPARE(merged.value(1350).memoryBytes, qint64(190910464));
}

void TestProviders::detailsReadMainProcessFacts()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-stat-t0"), QStringLiteral("proc/stat")));
    const QString dir = root.path() + QStringLiteral("/proc/4242");
    QVERIFY(QDir().mkpath(dir));
    QVERIFY(QFile::link(QStringLiteral("/home/user/project"), dir + QStringLiteral("/cwd")));
    const auto write = [&dir](const QString &name, const QByteArray &content) {
        QFile file(dir + QLatin1Char('/') + name);
        return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
    };
    QVERIFY(write(QStringLiteral("oom_score"), "667\n"));
    QVERIFY(write(QStringLiteral("oom_score_adj"), "200\n"));
    QVERIFY(write(QStringLiteral("cgroup"),
                  "0::/user.slice/user-1000.slice/user@1000.service/app.slice/"
                  "app-vesktop-1459.scope\n"));

    // 500 ticks at 100 Hz: five seconds after boot.
    const procdetails::Details details =
        procdetails::read(root.path(), 4242, 500, 100);
    QVERIFY(details.cwdReadable);
    QCOMPARE(details.cwd, QStringLiteral("/home/user/project"));
    QVERIFY(details.oomReadable);
    QCOMPARE(details.oomScore, 667);
    QCOMPARE(details.oomScoreAdj, 200);
    QVERIFY(details.cgroupPath.endsWith(QStringLiteral("/app-vesktop-1459.scope")));
    QCOMPARE(details.startedSecsSinceEpoch, qint64(1756500005));
}

void TestProviders::detailsMarkUnreadableFields()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(QDir().mkpath(root.path() + QStringLiteral("/proc/77")));

    // Nothing readable, as for another user's process: every field says so.
    const procdetails::Details details = procdetails::read(root.path(), 77, 500, 100);
    QVERIFY(!details.cwdReadable);
    QVERIFY(!details.oomReadable);
    QVERIFY(details.cgroupPath.isEmpty());
    QCOMPARE(details.startedSecsSinceEpoch, qint64(-1));
}

namespace {

bool writeCgroup(const QString &root, const QString &group, const QByteArray &cpuStat,
                 const QByteArray &memory)
{
    const QString dir = root + QStringLiteral("/sys/fs/cgroup") + group;
    if (!QDir().mkpath(dir)) {
        return false;
    }
    QFile cpu(dir + QStringLiteral("/cpu.stat"));
    if (!cpu.open(QIODevice::WriteOnly) || cpu.write(cpuStat) != cpuStat.size()) {
        return false;
    }
    if (memory.isEmpty()) {
        return true; // memory controller not enabled here
    }
    QFile mem(dir + QStringLiteral("/memory.current"));
    return mem.open(QIODevice::WriteOnly) && mem.write(memory) == memory.size();
}

} // namespace

void TestProviders::servicesReadCgroupUsage()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(writeCgroup(root.path(), QStringLiteral("/system.slice/a.service"),
                        "usage_usec 5338253\nuser_usec 4341751\n", "8847360\n"));
    QVERIFY(writeCgroup(root.path(), QStringLiteral("/system.slice/b.service"),
                        "usage_usec 10\n", QByteArray()));

    const services::CgroupUsage a =
        services::readCgroupUsage(root.path(), QStringLiteral("/system.slice/a.service"));
    QCOMPARE(a.cpuUsageUsec, qint64(5338253));
    QCOMPARE(a.memoryBytes, qint64(8847360));
    // No memory.current: unknown, not zero.
    const services::CgroupUsage b =
        services::readCgroupUsage(root.path(), QStringLiteral("/system.slice/b.service"));
    QCOMPARE(b.memoryBytes, qint64(-1));
    QCOMPARE(services::readCgroupUsage(root.path(), QString()).cpuUsageUsec, qint64(-1));
}

void TestProviders::servicesCpuShareFromCgroupDeltas()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QString group = QStringLiteral("/system.slice/a.service");
    QVERIFY(writeCgroup(root.path(), group, "usage_usec 1000000\n", "4096\n"));

    services::UsageTracker tracker(root.path(), 4);
    QVector<ServiceInfo> list(1);
    list[0].unit = QStringLiteral("a.service");
    list[0].controlGroup = group;

    tracker.update(list, 1000);
    QCOMPARE(list[0].cpuPercent, -1.0); // first reading: no delta yet
    QCOMPARE(list[0].memoryBytes, qint64(4096));

    // 0.5 s of CPU over 1 s on 4 CPUs: 12.5% of total capacity.
    QVERIFY(writeCgroup(root.path(), group, "usage_usec 1500000\n", "4096\n"));
    tracker.update(list, 1000);
    QCOMPARE(list[0].cpuPercent, 12.5);

    // A restarted service's counter starts again: treated as a first reading.
    QVERIFY(writeCgroup(root.path(), group, "usage_usec 200\n", "4096\n"));
    tracker.update(list, 1000);
    QCOMPARE(list[0].cpuPercent, -1.0);
}

// ---------------------------------------------------------------- zram

namespace {

const QByteArray kSwapsWithZram =
    "Filename\t\t\t\tType\t\tSize\t\tUsed\t\tPriority\n"
    "/dev/zram0                              partition\t32446460\t1024\t\t100\n"
    "/swapfile                               file\t\t4194300\t\t0\t\t-2\n";

} // namespace

void TestProviders::diskLeavesOutZramUsedAsSwap()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeBlockDevice(root.path(), QStringLiteral("nvme0n1"), 2000409264, false, false));
    QVERIFY(makeBlockDevice(root.path(), QStringLiteral("zram0"), 64893248, false, false));
    // A zram device holding a filesystem rather than swap stays a disk.
    QVERIFY(makeBlockDevice(root.path(), QStringLiteral("zram1"), 1048576, false, false));
    QVERIFY(writeFile(root.path() + QStringLiteral("/proc/swaps"), kSwapsWithZram));
    QVERIFY(place(root.path(), QStringLiteral("proc-diskstats-t0"),
                  QStringLiteral("proc/diskstats")));

    ProcfsDiskProvider provider(root.path());
    QStringList ids;
    for (const DiskDeviceInfo &device : provider.devices()) {
        ids.append(device.id);
    }
    QCOMPARE(ids, QStringList({QStringLiteral("nvme0n1"), QStringLiteral("zram1")}));
}

void TestProviders::memoryReadsZramSwapDevices()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(place(root.path(), QStringLiteral("proc-meminfo"), QStringLiteral("proc/meminfo")));
    QVERIFY(writeFile(root.path() + QStringLiteral("/proc/swaps"), kSwapsWithZram));
    const QString zram = root.path() + QStringLiteral("/sys/block/zram0");
    QVERIFY(writeFile(zram + QStringLiteral("/disksize"), "33225179136\n"));
    QVERIFY(writeFile(zram + QStringLiteral("/comp_algorithm"),
                      "lzo-rle lzo lz4 lz4hc [zstd] deflate 842\n"));
    QVERIFY(writeFile(zram + QStringLiteral("/mm_stat"),
                      "  4194304   1048576   1310720        0   1310720        0        0        0        0\n"));

    ProcfsMemoryProvider provider(root.path());
    const MemorySnapshot snapshot = provider.sample();
    // The swap file is not a zram device and is not listed.
    QCOMPARE(snapshot.zram.size(), 1);
    const ZramDevice &device = snapshot.zram.first();
    QCOMPARE(device.name, QStringLiteral("zram0"));
    QCOMPARE(device.diskSizeBytes, quint64(33225179136));
    QCOMPARE(device.algorithm, QStringLiteral("zstd"));
    QCOMPARE(device.originalBytes, qint64(4194304));
    QCOMPARE(device.compressedBytes, qint64(1048576));
    QCOMPARE(device.memoryUsedBytes, qint64(1310720));

    // Unreadable stats are unknown, not zero.
    QVERIFY(QFile::remove(zram + QStringLiteral("/mm_stat")));
    const MemorySnapshot later = provider.sample();
    QCOMPARE(later.zram.first().originalBytes, qint64(-1));
    QCOMPARE(later.zram.first().memoryUsedBytes, qint64(-1));
}

// ------------------------------------------------------------- batteries

namespace {

bool makeSupply(const QString &root, const QString &name,
                const QList<QPair<QString, QByteArray>> &attributes)
{
    const QString base = root + QStringLiteral("/sys/class/power_supply/") + name;
    for (const auto &attribute : attributes) {
        if (!writeFile(base + QLatin1Char('/') + attribute.first, attribute.second + "\n")) {
            return false;
        }
    }
    return true;
}

} // namespace

void TestProviders::batteryPeripheralNamedFromHidDevice()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    // The DualSense as this machine shows it: no model_name, no serial, the
    // name and address only in the HID device's uevent.
    QVERIFY(makeSupply(root.path(), QStringLiteral("ps-controller-battery-58:10:31:0b:0d:7f"),
                       {{QStringLiteral("type"), "Battery"},
                        {QStringLiteral("scope"), "Device"},
                        {QStringLiteral("status"), "Charging"},
                        {QStringLiteral("present"), "1"},
                        {QStringLiteral("capacity"), "25"},
                        {QStringLiteral("device/uevent"),
                         "DRIVER=playstation\nHID_NAME=Sony Interactive Entertainment "
                         "DualSense Wireless Controller\nHID_UNIQ=58:10:31:0b:0d:7f"}}));

    const QVector<BatterySnapshot> batteries = SysfsBatteryProvider(root.path()).sample();
    QCOMPARE(batteries.size(), 1);
    const BatterySnapshot &battery = batteries.first();
    QCOMPARE(battery.name,
             QStringLiteral("Sony Interactive Entertainment DualSense Wireless Controller"));
    QCOMPARE(battery.serial, QStringLiteral("58:10:31:0b:0d:7f"));
    QVERIFY(!battery.system);
    QCOMPARE(battery.state, BatterySnapshot::State::Charging);
    QCOMPARE(battery.percent, 25.0);
    // Nothing else is reported, and nothing is invented.
    QCOMPARE(battery.powerW, -1.0);
    QCOMPARE(battery.energyNowWh, -1.0);
    QCOMPARE(battery.secondsRemaining, -1.0);
    QCOMPARE(battery.cycleCount, -1);
}

void TestProviders::batterySystemFromEnergyAttributes()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeSupply(root.path(), QStringLiteral("BAT0"),
                       {{QStringLiteral("type"), "Battery"},
                        {QStringLiteral("status"), "Discharging"},
                        {QStringLiteral("present"), "1"},
                        {QStringLiteral("capacity"), "50"},
                        {QStringLiteral("model_name"), "5B10W51867"},
                        {QStringLiteral("manufacturer"), "SMP"},
                        {QStringLiteral("technology"), "Li-poly"},
                        {QStringLiteral("energy_now"), "28500000"},
                        {QStringLiteral("energy_full"), "57000000"},
                        {QStringLiteral("energy_full_design"), "60000000"},
                        {QStringLiteral("power_now"), "9500000"},
                        {QStringLiteral("voltage_now"), "15400000"},
                        {QStringLiteral("cycle_count"), "212"}}));

    const BatterySnapshot battery = SysfsBatteryProvider(root.path()).sample().value(0);
    QCOMPARE(battery.id, QStringLiteral("BAT0"));
    QCOMPARE(battery.name, QStringLiteral("5B10W51867"));
    QVERIFY(battery.system); // no scope attribute: a laptop pack
    QVERIFY(qAbs(battery.energyNowWh - 28.5) < kEpsilon);
    QVERIFY(qAbs(battery.energyFullWh - 57.0) < kEpsilon);
    QVERIFY(qAbs(battery.energyFullDesignWh - 60.0) < kEpsilon);
    QVERIFY(qAbs(battery.powerW - 9.5) < kEpsilon);
    QVERIFY(qAbs(battery.voltageV - 15.4) < kEpsilon);
    QCOMPARE(battery.cycleCount, 212);
    // 28.5 Wh at 9.5 W: three hours to empty.
    QVERIFY(qAbs(battery.secondsRemaining - 3 * 3600.0) < 1e-3);
}

void TestProviders::batterySystemFromChargeAttributes()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    // Charge in µAh and a signed current in µA, as many drivers report it.
    QVERIFY(makeSupply(root.path(), QStringLiteral("BAT1"),
                       {{QStringLiteral("type"), "Battery"},
                        {QStringLiteral("scope"), "System"},
                        {QStringLiteral("status"), "Charging"},
                        {QStringLiteral("charge_now"), "2000000"},
                        {QStringLiteral("charge_full"), "4000000"},
                        {QStringLiteral("charge_full_design"), "5000000"},
                        {QStringLiteral("current_now"), "-1000000"},
                        {QStringLiteral("voltage_now"), "12000000"},
                        {QStringLiteral("voltage_min_design"), "10000000"},
                        {QStringLiteral("cycle_count"), "0"}}));

    const BatterySnapshot battery = SysfsBatteryProvider(root.path()).sample().value(0);
    QVERIFY(battery.system);
    // Charge × design voltage: 2 Ah × 10 V.
    QVERIFY(qAbs(battery.energyNowWh - 20.0) < kEpsilon);
    QVERIFY(qAbs(battery.energyFullWh - 40.0) < kEpsilon);
    QVERIFY(qAbs(battery.energyFullDesignWh - 50.0) < kEpsilon);
    // |current| × present voltage: 1 A × 12 V.
    QVERIFY(qAbs(battery.powerW - 12.0) < kEpsilon);
    // A zero cycle count means "no counter".
    QCOMPARE(battery.cycleCount, -1);
    // 20 Wh to go at 12 W.
    QVERIFY(qAbs(battery.secondsRemaining - 20.0 / 12.0 * 3600.0) < 1e-3);
    // No capacity attribute: no percentage.
    QCOMPARE(battery.percent, -1.0);
}

void TestProviders::batteryCapacityLevelOnly()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeSupply(root.path(), QStringLiteral("hid-mouse-battery"),
                       {{QStringLiteral("type"), "Battery"},
                        {QStringLiteral("scope"), "Device"},
                        {QStringLiteral("status"), "Discharging"},
                        {QStringLiteral("capacity_level"), "Normal"},
                        {QStringLiteral("model_name"), "Mouse"}}));

    const BatterySnapshot battery = SysfsBatteryProvider(root.path()).sample().value(0);
    QCOMPARE(battery.percent, -1.0);
    QCOMPARE(battery.capacityLevel, QStringLiteral("Normal"));
}

void TestProviders::batterySkipsMainsAndAbsentPacks()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeSupply(root.path(), QStringLiteral("AC"),
                       {{QStringLiteral("type"), "Mains"}, {QStringLiteral("online"), "1"}}));
    QVERIFY(makeSupply(root.path(), QStringLiteral("BAT1"),
                       {{QStringLiteral("type"), "Battery"}, {QStringLiteral("present"), "0"}}));
    QVERIFY(makeSupply(root.path(), QStringLiteral("BAT0"),
                       {{QStringLiteral("type"), "Battery"}, {QStringLiteral("capacity"), "80"}}));

    const QVector<BatterySnapshot> batteries = SysfsBatteryProvider(root.path()).sample();
    QCOMPARE(batteries.size(), 1);
    QCOMPARE(batteries.first().id, QStringLiteral("BAT0"));
}

void TestProviders::batteryRemovedBetweenSamplesDisappears()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QVERIFY(makeSupply(root.path(), QStringLiteral("hidpp_battery_0"),
                       {{QStringLiteral("type"), "Battery"},
                        {QStringLiteral("scope"), "Device"},
                        {QStringLiteral("capacity"), "95"}}));
    SysfsBatteryProvider provider(root.path());
    QCOMPARE(provider.sample().size(), 1);

    QVERIFY(QDir(root.path() + QStringLiteral("/sys/class/power_supply/hidpp_battery_0"))
                .removeRecursively());
    QVERIFY(provider.sample().isEmpty());
}

// ------------------------------------------------------------ core grid

void TestProviders::coreGridFitsTallWindow()
{
    // 32 threads in the tall window that drew 60 × 300 px slivers at a
    // fixed 8 columns: 4 × 8 keeps the cells near square.
    QCOMPARE(coregrid::columnsFor(32, 540, 1235, 6), 4);
    // The same 32 in a wide, short area go wide.
    QCOMPARE(coregrid::columnsFor(32, 1400, 500, 6), 8);
}

void TestProviders::coreGridAvoidsOrphanRow()
{
    // 20 threads were 8 + 8 + 4; 5 × 4 fills every row.
    QCOMPARE(coregrid::columnsFor(20, 1380, 960, 6), 5);
    // Not shown yet (no area): a square-ish guess rather than one column.
    QCOMPARE(coregrid::columnsFor(16, 0, 0, 6), 4);
}

void TestProviders::coreGridKeepsLayoutOnSmallResize()
{
    const int columns = coregrid::columnsFor(32, 540, 1235, 6);
    // A few pixels either way (a scroll bar appearing) never flips it.
    QCOMPARE(coregrid::columnsFor(32, 525, 1235, 6, columns), columns);
    QCOMPARE(coregrid::columnsFor(32, 540, 1200, 6, columns), columns);
}

QTEST_MAIN(TestProviders)
#include "tst_providers.moc"
