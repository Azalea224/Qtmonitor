#pragma once

#include <QString>
#include <QStringList>

// A freedesktop .desktop file's [Desktop Entry] group: read, and edited in
// place.
//
// Edits keep every other line of the file byte-for-byte (comments, other
// groups, other locales, key order) and change only the keys that are set.
// That matters here because the one place this writes is a user's own
// autostart entry, which they may have edited by hand.
class DesktopFile
{
public:
    explicit DesktopFile(const QString &path);

    bool isValid() const { return m_valid; }
    const QString &path() const { return m_path; }

    // The raw value with the spec's escapes (\s \n \t \r \\) decoded, or
    // `fallback` if the key is absent.
    QString value(const QString &key, const QString &fallback = {}) const;
    bool boolValue(const QString &key, bool fallback) const;
    // A ';'-separated list, empty items dropped.
    QStringList listValue(const QString &key) const;
    bool hasKey(const QString &key) const;

    // Localised lookup: Name[ll_CC@mod], Name[ll_CC], Name[ll@mod],
    // Name[ll], then Name, for the current locale.
    QString localizedValue(const QString &key) const;

    QString name() const { return localizedValue(QStringLiteral("Name")); }
    QString comment() const { return localizedValue(QStringLiteral("Comment")); }

    // Sets a key in [Desktop Entry], replacing the existing line or adding
    // one at the end of the group. Not written until save().
    void setValue(const QString &key, const QString &value);
    void setBoolValue(const QString &key, bool value);

    // Writes atomically. Returns an empty string or the reason it failed.
    QString save() const;

private:
    // Index into m_lines of `key=` inside [Desktop Entry], or -1.
    int findLine(const QString &key) const;

    QString m_path;
    QStringList m_lines;
    int m_groupStart = -1; // the "[Desktop Entry]" header line
    int m_groupEnd = -1;   // one past the group's last line
    bool m_valid = false;
};
