#pragma once
#include "core/Data.h"

// Snapshot the installed tool once per search. A supported format is not
// evidence that this particular base/draft pair has run successfully.
namespace DraftCompatibility {
struct Tool {
    QString version;
    Data::Map rule;
    QString source="unknown";
    Data::Map assess(const Data::Map &package, bool local=false) const;
};
Tool installed(const QString &engine);
Data::Map probe(const QString &engine,const QString &version);
void invalidate(const QString &engine);
Data::Map facts(const Data::Map &config,const QString &library={},const QStringList &tags={});
}
