#pragma once

#include <QString>

// A view that filters its contents by the header bar's search entry. The
// header owns the one search field; views implementing this receive its text
// and keep their own filtering logic.
class Searchable
{
public:
    virtual ~Searchable() = default;

    virtual void setSearchText(const QString &text) = 0;
    // Shown in the empty search field, e.g. "Search by name, PID, …".
    virtual QString searchPlaceholder() const = 0;
};
