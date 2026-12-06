#include "desktopfile.h"

#include <QFile>
#include <QLocale>
#include <QSaveFile>
#include <QTextStream>

namespace {

const QString kGroup = QStringLiteral("[Desktop Entry]");

QString unescape(const QString &raw)
{
    QString out;
    out.reserve(raw.size());
    for (qsizetype i = 0; i < raw.size(); ++i) {
        const QChar c = raw.at(i);
        if (c != QLatin1Char('\\') || i + 1 >= raw.size()) {
            out.append(c);
            continue;
        }
        const QChar next = raw.at(++i);
        switch (next.unicode()) {
        case 's': out.append(QLatin1Char(' ')); break;
        case 'n': out.append(QLatin1Char('\n')); break;
        case 't': out.append(QLatin1Char('\t')); break;
        case 'r': out.append(QLatin1Char('\r')); break;
        case '\\': out.append(QLatin1Char('\\')); break;
        default:
            // Not a string escape (';' in lists keeps its backslash for the
            // list splitter): left as written.
            out.append(QLatin1Char('\\'));
            out.append(next);
            break;
        }
    }
    return out;
}

} // namespace

DesktopFile::DesktopFile(const QString &path)
    : m_path(path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }
    QTextStream in(&file);
    while (!in.atEnd()) {
        m_lines.append(in.readLine());
    }

    for (int i = 0; i < m_lines.size(); ++i) {
        const QString trimmed = m_lines.at(i).trimmed();
        if (!trimmed.startsWith(QLatin1Char('['))) {
            continue;
        }
        if (m_groupStart >= 0) {
            m_groupEnd = i;
            break;
        }
        if (trimmed == kGroup) {
            m_groupStart = i;
        }
    }
    if (m_groupStart >= 0 && m_groupEnd < 0) {
        m_groupEnd = int(m_lines.size());
    }
    m_valid = m_groupStart >= 0;
}

int DesktopFile::findLine(const QString &key) const
{
    if (!m_valid) {
        return -1;
    }
    for (int i = m_groupStart + 1; i < m_groupEnd; ++i) {
        const QString &line = m_lines.at(i);
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0 || line.trimmed().startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (QStringView(line).left(eq).trimmed() == key) {
            return i;
        }
    }
    return -1;
}

bool DesktopFile::hasKey(const QString &key) const
{
    return findLine(key) >= 0;
}

QString DesktopFile::value(const QString &key, const QString &fallback) const
{
    const int i = findLine(key);
    if (i < 0) {
        return fallback;
    }
    const QString &line = m_lines.at(i);
    return unescape(line.mid(line.indexOf(QLatin1Char('=')) + 1).trimmed());
}

bool DesktopFile::boolValue(const QString &key, bool fallback) const
{
    const QString v = value(key).trimmed().toLower();
    if (v == QLatin1String("true") || v == QLatin1String("1")) {
        return true;
    }
    if (v == QLatin1String("false") || v == QLatin1String("0")) {
        return false;
    }
    return fallback;
}

QStringList DesktopFile::listValue(const QString &key) const
{
    return value(key).split(QLatin1Char(';'), Qt::SkipEmptyParts);
}

QString DesktopFile::localizedValue(const QString &key) const
{
    // QLocale::name() is "ll_CC"; the modifier is rarely set and Qt does not
    // expose it, so the lookup covers the forms that matter in practice.
    const QString full = QLocale().name();
    const QString lang = full.section(QLatin1Char('_'), 0, 0);
    for (const QString &suffix : {full, lang}) {
        if (suffix.isEmpty()) {
            continue;
        }
        const QString v = value(key + QLatin1Char('[') + suffix + QLatin1Char(']'));
        if (!v.isEmpty()) {
            return v;
        }
    }
    return value(key);
}

void DesktopFile::setValue(const QString &key, const QString &value)
{
    if (!m_valid) {
        m_lines.append(kGroup);
        m_groupStart = int(m_lines.size()) - 1;
        m_groupEnd = int(m_lines.size());
        m_valid = true;
    }
    const QString line = key + QLatin1Char('=') + value;
    const int i = findLine(key);
    if (i >= 0) {
        m_lines[i] = line;
        return;
    }
    // After the group's last non-blank line, so a blank separator before the
    // next group stays where it was.
    int at = m_groupEnd;
    while (at - 1 > m_groupStart && m_lines.at(at - 1).trimmed().isEmpty()) {
        --at;
    }
    m_lines.insert(at, line);
    ++m_groupEnd;
}

void DesktopFile::setBoolValue(const QString &key, bool value)
{
    setValue(key, value ? QStringLiteral("true") : QStringLiteral("false"));
}

QString DesktopFile::save() const
{
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return file.errorString();
    }
    QTextStream out(&file);
    for (const QString &line : m_lines) {
        out << line << '\n';
    }
    out.flush();
    if (!file.commit()) {
        return file.errorString();
    }
    return {};
}
