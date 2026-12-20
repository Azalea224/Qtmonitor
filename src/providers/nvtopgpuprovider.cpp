#include "nvtopgpuprovider.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>

#include <algorithm>

#include "optionaltools.h"

namespace {

// nvtop's refresh period in tenths of a second; one reading per second
// matches the sampler's default cadence.
const QString kDelayTenths = QStringLiteral("10");

// How long the constructor waits for the first reading. nvtop takes ~0.3 s
// to produce one; a card wedged badly enough to stall NVML must not hold the
// window back, so past this the app starts on the DRM backend alone.
constexpr int kStartupWaitMsec = 1500;

// Readings older than this are reported as unknown rather than frozen on
// screen. A little over two refresh periods tolerates one late iteration.
constexpr qint64 kStaleMsec = 2500;

// A crashing nvtop is restarted at most this often.
constexpr qint64 kRestartBackoffMsec = 5000;

// After this many loop runs in a row end without a single reading, the loop
// is given up on (an nvtop with -s but no -l, or one that crashes in loop
// mode) and each tick spawns a one-shot `nvtop -s` instead: dearer, but
// still measuring.
constexpr int kMaxLoopFailures = 3;

// A one-shot run that has not finished by now is killed.
constexpr qint64 kSnapshotTimeoutMsec = 5000;

// The "nvtop_snapshot_format_version" this code reads, nvtop 4's first.
constexpr int kFormatVersion = 1;

// RFC 7464's record separator, which nvtop 4 puts around each loop record.
constexpr char kRecordSeparator = '\x1e';

enum class Vendor { Unknown, Nvidia, Amd, Intel };

Vendor vendorFromDriver(const QString &driver)
{
    if (driver.startsWith(QLatin1String("nvidia")) || driver == QLatin1String("nouveau")) {
        return Vendor::Nvidia;
    }
    if (driver == QLatin1String("amdgpu") || driver == QLatin1String("radeon")) {
        return Vendor::Amd;
    }
    if (driver == QLatin1String("i915") || driver == QLatin1String("xe")) {
        return Vendor::Intel;
    }
    return Vendor::Unknown;
}

Vendor vendorFromName(const QString &name)
{
    const QString lower = name.toLower();
    for (const char *word : {"nvidia", "geforce", "quadro", "tesla"}) {
        if (lower.contains(QLatin1String(word))) {
            return Vendor::Nvidia;
        }
    }
    for (const char *word : {"amd", "radeon"}) {
        if (lower.contains(QLatin1String(word))) {
            return Vendor::Amd;
        }
    }
    if (lower.contains(QLatin1String("intel"))) {
        return Vendor::Intel;
    }
    return Vendor::Unknown;
}

QString defaultDriver(Vendor vendor)
{
    switch (vendor) {
    case Vendor::Nvidia:
        return QStringLiteral("nvidia");
    case Vendor::Amd:
        return QStringLiteral("amdgpu");
    case Vendor::Intel:
        return QStringLiteral("i915");
    case Vendor::Unknown:
        break;
    }
    return {};
}

QSet<QString> nameWords(const QString &name)
{
    static const QRegularExpression separators(QStringLiteral("[^a-z0-9]+"));
    // Vendor words say nothing a vendor check has not already said, and would
    // otherwise make every NVIDIA card a partial match for every other.
    static const QSet<QString> ignored = {
        QStringLiteral("nvidia"), QStringLiteral("amd"), QStringLiteral("intel"),
        QStringLiteral("corporation"), QStringLiteral("graphics"),
    };
    QSet<QString> words;
    const QStringList parts = name.toLower().split(separators, Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        if (!ignored.contains(part)) {
            words.insert(part);
        }
    }
    return words;
}

// "52C", "40W", "1155MHz", "3%", "25757220864" → the leading number.
// Fahrenheit is converted, in case nvtop's own config asked for it.
double parseValue(const QJsonValue &value)
{
    if (value.isDouble()) {
        return value.toDouble();
    }
    if (!value.isString()) {
        return -1.0; // null, or absent
    }
    const QString text = value.toString().trimmed();
    int end = 0;
    while (end < text.size()
           && (text.at(end).isDigit() || text.at(end) == QLatin1Char('.'))) {
        ++end;
    }
    bool ok = false;
    const double number = text.left(end).toDouble(&ok);
    if (!ok) {
        return -1.0;
    }
    if (text.mid(end) == QLatin1String("F")) {
        return (number - 32.0) * 5.0 / 9.0;
    }
    return number;
}

quint64 parseBytes(const QJsonValue &value)
{
    const double bytes = parseValue(value);
    return bytes > 0.0 ? static_cast<quint64>(bytes) : 0;
}

double maxMeasured(double a, double b)
{
    if (a < 0.0 && b < 0.0) {
        return -1.0;
    }
    return qMax(a, b);
}

// nvtop 4 prints the SI base unit of everything; the snapshot holds what the
// pages show. An unmeasured value stays the -1 it is.
double scaled(double value, double factor)
{
    return value < 0.0 ? value : value * factor;
}

// Millikelvin, as nvtop 4 prints temperatures.
double celsiusFromMillikelvin(double value)
{
    return value < 0.0 ? value : value / 1000.0 - 273.15;
}

// "0000:01:00.0", lower-cased: the form sysfs uses for a DRM card's id.
// Anything else nvtop might put in "pci" is not an address to match on.
QString pciAddress(const QJsonValue &value)
{
    static const QRegularExpression pattern(
        QStringLiteral("^[0-9a-f]{4,}:[0-9a-f]{2}:[0-9a-f]{2}\\.[0-7]$"));
    const QString text = value.toString().trimmed().toLower();
    return pattern.match(text).hasMatch() ? text : QString();
}

// The video figure of a device or a process: the busier of the encoder and
// the decoder, or the one "encode_decode" nvtop 4 prints in their place for
// hardware where the two share an engine.
double videoPercent(const QJsonObject &object)
{
    const double shared = parseValue(object.value(QLatin1String("encode_decode")));
    if (shared >= 0.0) {
        return shared;
    }
    return maxMeasured(parseValue(object.value(QLatin1String("encode"))),
                       parseValue(object.value(QLatin1String("decode"))));
}

// A pid is a string up to nvtop 3 and a number from nvtop 4.
int parsePid(const QJsonValue &value)
{
    if (value.isDouble()) {
        return value.toInt(-1);
    }
    bool ok = false;
    const int pid = value.toString().toInt(&ok);
    return ok ? pid : -1;
}

// Command lines are the one field carrying arbitrary text, and nothing here
// uses them. Blanking their values before parsing means one process with a
// quote or control character in its argv cannot invalidate the whole
// reading, whatever nvtop's escaping does with it. The line itself stays,
// with its trailing comma if it had one, so the object around it remains
// well-formed wherever the field is printed.
QByteArray withoutCommandLines(const QByteArray &json)
{
    QByteArray result;
    result.reserve(json.size());
    const QList<QByteArray> lines = json.split('\n');
    for (const QByteArray &line : lines) {
        const QByteArray trimmed = line.trimmed();
        if (trimmed.startsWith("\"cmdline\"")) {
            result += trimmed.endsWith(',') ? "\"cmdline\": \"\",\n" : "\"cmdline\": \"\"\n";
            continue;
        }
        result += line;
        result += '\n';
    }
    return result;
}

} // namespace

namespace nvtop {

bool parse(const QByteArray &json, QVector<Device> &out)
{
    out.clear();
    QJsonParseError error;
    const QJsonDocument document =
        QJsonDocument::fromJson(withoutCommandLines(json), &error);
    if (error.error != QJsonParseError::NoError) {
        return false;
    }

    // Two formats. Up to nvtop 3 the document is an array of devices whose
    // values are strings carrying their unit. nvtop 4 wraps the array in an
    // object that names its format version, and prints plain numbers in SI
    // base units. A version this code has not seen means the values may have
    // changed meaning, so it is refused rather than misread.
    QJsonArray devices;
    bool baseUnits = false;
    if (document.isArray()) {
        devices = document.array();
    } else {
        const QJsonObject root = document.object();
        const QJsonValue list = root.value(QLatin1String("devices"));
        if (root.value(QLatin1String("nvtop_snapshot_format_version")).toInt() != kFormatVersion
            || !list.isArray()) {
            return false;
        }
        devices = list.toArray();
        baseUnits = true;
    }

    for (const QJsonValue &entry : std::as_const(devices)) {
        if (!entry.isObject()) {
            out.clear();
            return false;
        }
        const QJsonObject object = entry.toObject();

        Device device;
        device.name = object.value(QLatin1String("device_name")).toString().trimmed();
        device.pci = pciAddress(object.value(QLatin1String("pci")));
        GpuSnapshot &snapshot = device.snapshot;
        snapshot.busyPercent = parseValue(object.value(QLatin1String("gpu_util")));
        snapshot.videoPercent = videoPercent(object);
        snapshot.memTotalBytes = parseBytes(object.value(QLatin1String("mem_total")));
        snapshot.memUsedBytes = parseBytes(object.value(QLatin1String("mem_used")));
        snapshot.temperatureC = parseValue(object.value(QLatin1String("temp")));
        snapshot.powerWatts = parseValue(object.value(QLatin1String("power_draw")));
        snapshot.clockMhz = parseValue(object.value(QLatin1String("gpu_clock")));
        // A percentage in both formats; nvtop 4 prints RPM under its own key.
        snapshot.fanPercent = parseValue(object.value(QLatin1String("fan_speed")));
        if (baseUnits) {
            snapshot.temperatureC = celsiusFromMillikelvin(snapshot.temperatureC);
            snapshot.powerWatts = scaled(snapshot.powerWatts, 1e-3); // milliwatts
            snapshot.clockMhz = scaled(snapshot.clockMhz, 1e-6);     // hertz
        }

        const QJsonArray processes = object.value(QLatin1String("processes")).toArray();
        for (const QJsonValue &processValue : processes) {
            const QJsonObject process = processValue.toObject();
            const int pid = parsePid(process.value(QLatin1String("pid")));
            if (pid <= 0) {
                continue;
            }
            GpuProcessUsage usage;
            usage.graphicsPercent = parseValue(process.value(QLatin1String("gpu_usage")));
            usage.videoPercent = videoPercent(process);
            const double memory = parseValue(process.value(QLatin1String("gpu_mem_bytes_alloc")));
            usage.memoryBytes = memory < 0.0 ? -1 : qint64(memory);
            device.processes.insert(pid, usage);
        }
        out.append(device);
    }
    return true;
}

QHash<int, GpuProcessUsage> mergeProcesses(const QVector<Device> &devices, int deviceCount)
{
    QHash<int, GpuProcessUsage> usage;
    for (int i = 0; i < devices.size() && i < deviceCount; ++i) {
        const QHash<int, GpuProcessUsage> &processes = devices.at(i).processes;
        for (auto it = processes.cbegin(); it != processes.cend(); ++it) {
            GpuProcessUsage &slot = usage[it.key()];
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
    }
    return usage;
}

QVector<QString> matchDevices(const QVector<QString> &nvtopNames,
                              const QVector<GpuDeviceInfo> &drmDevices,
                              const QVector<QString> &pciAddresses)
{
    QVector<QString> result(nvtopNames.size());
    QVector<bool> taken(drmDevices.size(), false);

    // A device that came with its PCI address needs no guessing: that
    // address is the DRM card's id, or the id of a card only nvtop sees.
    // Settled before the name passes so no other device can take its card.
    for (int i = 0; i < nvtopNames.size() && i < pciAddresses.size(); ++i) {
        const QString &address = pciAddresses.at(i);
        if (address.isEmpty() || result.contains(address)) {
            continue;
        }
        result[i] = address;
        for (int j = 0; j < drmDevices.size(); ++j) {
            if (drmDevices.at(j).id.compare(address, Qt::CaseInsensitive) == 0) {
                result[i] = drmDevices.at(j).id;
                taken[j] = true;
                break;
            }
        }
    }

    // Two passes. The first pairs only devices whose vendor is known on both
    // sides and agrees; the second lets the leftovers — a name with no
    // vendor word, a driver this code does not know — take whatever card is
    // still free. Doing it in one greedy pass would let an unrecognised
    // device claim, say, the NVIDIA card before the real NVIDIA device got
    // to it.
    for (const bool requireVendor : {true, false}) {
        for (int i = 0; i < nvtopNames.size(); ++i) {
            if (!result.at(i).isEmpty()) {
                continue;
            }
            const Vendor vendor = vendorFromName(nvtopNames.at(i));
            const QSet<QString> words = nameWords(nvtopNames.at(i));

            int best = -1;
            int bestScore = -1;
            for (int j = 0; j < drmDevices.size(); ++j) {
                if (taken.at(j)) {
                    continue;
                }
                const Vendor drmVendor = vendorFromDriver(drmDevices.at(j).driver);
                const bool known = vendor != Vendor::Unknown && drmVendor != Vendor::Unknown;
                if (known && vendor != drmVendor) {
                    continue; // never across vendors
                }
                if (requireVendor && !known) {
                    continue;
                }
                const int score = int((words & nameWords(drmDevices.at(j).name)).size());
                // Strictly greater: on a tie the earlier card wins, which
                // pairs identical cards in listing order.
                if (score > bestScore) {
                    best = j;
                    bestScore = score;
                }
            }
            if (best >= 0) {
                taken[best] = true;
                result[i] = drmDevices.at(best).id;
            }
        }
    }
    return result;
}

QVector<QByteArray> takeDocuments(QByteArray &buffer)
{
    QVector<QByteArray> documents;

    const int firstSeparator = buffer.indexOf(kRecordSeparator);
    if (firstSeparator >= 0) {
        // nvtop 4: every record sits between two separators, so two records
        // in a row have a pair of them between. Bytes ahead of the first
        // separator belong to no record.
        buffer.remove(0, firstSeparator);
        for (;;) {
            int start = 0;
            while (start < buffer.size() && buffer.at(start) == kRecordSeparator) {
                ++start;
            }
            int end = buffer.indexOf(kRecordSeparator, start);
            if (end < 0 && buffer.endsWith("\n}\n")) {
                // RFC 7464 itself has no closing separator, only a line
                // feed. The object's own closing brace is the one brace at
                // the start of a line, so a record ending there is whole
                // and need not wait a full period for the next one.
                end = buffer.size();
            }
            if (end < 0) {
                buffer.remove(0, start - 1); // one separator, then the partial record
                break;
            }
            const QByteArray record = buffer.mid(start, end - start).trimmed();
            if (!record.isEmpty()) {
                documents.append(record);
            }
            // The closing separator stays, as the opening one of what follows.
            buffer.remove(0, end);
            if (buffer.isEmpty()) {
                break;
            }
        }
    } else {
        // Up to nvtop 3: bare arrays one after another.
        for (;;) {
            int start = -1;
            if (buffer.startsWith("[\n")) {
                start = 0;
            } else {
                const int found = buffer.indexOf("\n[\n");
                start = found < 0 ? -1 : found + 1;
            }
            if (start < 0) {
                break;
            }
            const int close = buffer.indexOf("\n]\n", start);
            if (close < 0) {
                buffer.remove(0, start); // keep the partial array
                break;
            }
            const int end = close + 3;
            documents.append(buffer.mid(start, end - start));
            buffer.remove(0, end);
        }
    }
    // Garbage with no record in sight would otherwise grow forever.
    if (buffer.size() > 4 * 1024 * 1024) {
        buffer.clear();
    }
    return documents;
}

} // namespace nvtop

NvtopGpuProvider::NvtopGpuProvider(QObject *parent)
    : QObject(parent)
{
    if (!optionaltools::isAvailable(optionaltools::Tool::Nvtop)) {
        return;
    }

    m_process = new QProcess(this);
    // stderr carries nothing useful and would only fill the pipe.
    m_process->setStandardErrorFile(QProcess::nullDevice());
    connect(m_process, &QProcess::readyReadStandardOutput, this,
            &NvtopGpuProvider::readOutput);
    connect(m_process, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus status) {
                if (m_snapshotMode) {
                    // Output of a run that was killed or failed is discarded.
                    const QByteArray output = m_process->readAllStandardOutput();
                    QVector<nvtop::Device> devices;
                    if (status == QProcess::NormalExit && exitCode == 0
                        && nvtop::parse(output, devices)) {
                        applyDocument(devices);
                    }
                    return;
                }
                // Whatever arrived after the last complete array is unusable.
                m_buffer.clear();
                if (!m_documentSinceStart && ++m_loopFailures >= kMaxLoopFailures) {
                    m_snapshotMode = true;
                }
            });

    // The loop's first array takes a full refresh period (~1.1 s) to appear,
    // too long to hold the window back for. A one-shot snapshot takes ~0.3 s
    // and fixes the device list, so the sidebar has its GPU rows on the
    // first frame; the loop, started alongside it, takes over from there.
    // This is the only blocking wait in the class, and it runs before the UI
    // is built.
    startProcess();
    QProcess probe;
    probe.setStandardErrorFile(QProcess::nullDevice());
    probe.start(optionaltools::path(optionaltools::Tool::Nvtop), {QStringLiteral("-s")});
    if (probe.waitForFinished(kStartupWaitMsec) && probe.exitStatus() == QProcess::NormalExit
        && probe.exitCode() == 0) {
        QVector<nvtop::Device> devices;
        if (nvtop::parse(probe.readAllStandardOutput(), devices)) {
            applyDocument(devices);
        }
    } else {
        probe.kill();
        probe.waitForFinished(500);
    }
    if (m_names.isEmpty()) {
        m_process->kill();
        m_process->waitForFinished(500);
    }
}

NvtopGpuProvider::~NvtopGpuProvider()
{
    if (m_process && m_process->state() != QProcess::NotRunning) {
        m_process->kill();
        m_process->waitForFinished(500);
    }
}

void NvtopGpuProvider::startProcess()
{
    m_buffer.clear();
    m_documentSinceStart = false;
    m_lastStart.start();
    if (m_snapshotMode) {
        m_process->start(optionaltools::path(optionaltools::Tool::Nvtop),
                         {QStringLiteral("-s")});
        return;
    }
    m_process->start(optionaltools::path(optionaltools::Tool::Nvtop),
                     {QStringLiteral("-l"), QStringLiteral("-d"), kDelayTenths});
}

void NvtopGpuProvider::readOutput()
{
    if (m_snapshotMode) {
        return; // read whole on exit
    }
    m_buffer += m_process->readAllStandardOutput();
    const QVector<QByteArray> documents = nvtop::takeDocuments(m_buffer);
    // Only the newest reading matters when several arrived at once.
    for (auto it = documents.crbegin(); it != documents.crend(); ++it) {
        QVector<nvtop::Device> devices;
        if (nvtop::parse(*it, devices)) {
            applyDocument(devices);
            break;
        }
    }
}

void NvtopGpuProvider::applyDocument(const QVector<nvtop::Device> &devices)
{
    if (m_names.isEmpty()) {
        // The first reading fixes the device list for the session, as with
        // every other backend; hotplugged GPUs need a restart.
        for (const nvtop::Device &device : devices) {
            m_names.append(device.name);
            m_pciAddresses.append(device.pci);
            m_memTotals.append(device.snapshot.memTotalBytes);
        }
    }

    m_snapshots.clear();
    for (int i = 0; i < devices.size() && i < m_names.size(); ++i) {
        m_snapshots.append(devices.at(i).snapshot);
    }
    m_processUsage = nvtop::mergeProcesses(devices, int(m_names.size()));
    m_lastDocument.start();
    m_documentSinceStart = true;
    m_loopFailures = 0;
}

void NvtopGpuProvider::matchTo(const QVector<GpuDeviceInfo> &drmDevices)
{
    const QVector<QString> matched =
        nvtop::matchDevices(m_names, drmDevices, m_pciAddresses);
    m_ids.clear();
    m_devices.clear();

    for (int i = 0; i < m_names.size(); ++i) {
        GpuDeviceInfo info;
        const QString &drmId = matched.at(i);
        info.id = drmId.isEmpty() ? QStringLiteral("nvtop:%1").arg(i) : drmId;
        info.name = m_names.at(i);
        info.memTotalBytes = m_memTotals.at(i);
        info.metricsAvailable = true;

        // The DRM side knows the bound driver for certain; nvtop only
        // implies it. gpusensors keys off this string.
        const auto drm = std::find_if(drmDevices.cbegin(), drmDevices.cend(),
                                      [&drmId](const GpuDeviceInfo &candidate) {
                                          return candidate.id == drmId;
                                      });
        info.driver = drm != drmDevices.cend() ? drm->driver
                                               : defaultDriver(vendorFromName(info.name));

        m_ids.append(info.id);
        m_devices.append(info);
    }
}

bool NvtopGpuProvider::isFresh() const
{
    return m_lastDocument.isValid() && m_lastDocument.elapsed() <= kStaleMsec;
}

QSet<QString> NvtopGpuProvider::measuredIds() const
{
    if (!isFresh()) {
        return {};
    }
    return QSet<QString>(m_ids.cbegin(), m_ids.cend());
}

bool NvtopGpuProvider::isAvailable() const
{
    return !m_names.isEmpty();
}

QVector<GpuDeviceInfo> NvtopGpuProvider::devices() const
{
    return m_devices;
}

void NvtopGpuProvider::setProcessSamplingEnabled(bool enabled)
{
    m_processSamplingEnabled = enabled;
}

QVector<GpuSnapshot> NvtopGpuProvider::sample()
{
    if (!isAvailable()) {
        return {};
    }

    if (m_process->state() == QProcess::NotRunning) {
        // One-shot mode spawns every tick; the loop restarts with a backoff.
        if (m_snapshotMode || m_lastStart.elapsed() > kRestartBackoffMsec) {
            startProcess();
        }
    } else if (m_snapshotMode && m_lastStart.elapsed() > kSnapshotTimeoutMsec) {
        m_process->kill();
    }

    const bool fresh = isFresh();
    QVector<GpuSnapshot> result;
    result.reserve(m_ids.size());
    for (int i = 0; i < m_ids.size(); ++i) {
        // A stale card still gets an entry, all unknown, so the merge falls
        // through to the DRM readings instead of serving old numbers.
        GpuSnapshot snapshot = fresh && i < m_snapshots.size() ? m_snapshots.at(i)
                                                               : GpuSnapshot{};
        snapshot.id = m_ids.at(i);
        result.append(snapshot);
    }
    return result;
}

QHash<int, GpuProcessUsage> NvtopGpuProvider::sampleProcesses()
{
    if (!m_processSamplingEnabled || !isFresh()) {
        return {};
    }
    return m_processUsage;
}
