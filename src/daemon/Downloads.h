#pragma once
#include "models/Library.h"
#include <memory>

class Downloads {
    std::unique_ptr<QLockFile> lock;
    std::unique_ptr<Library> library;
    QString lastError;
    Data::List inactive;
    QDateTime savedAt;
    Data::List statuses() const;
    // Terminal rows are immutable for a given operation. A new request for
    // the same model must not satisfy an older CLI waiter.
    QHash<QString,Data::Map> outcomes;
    QHash<QString,QString> latest;
    QQueue<QString> recent;
    void settle(Data::Map row);
    int active() const;
  public:
    bool busy() const { return active() != 0; }
    void release();
    Data::Map snapshot();
    Data::Map command(const Data::Map &request);
};
