#pragma once
#include "core/Data.h"

namespace DraftRuleFeed {
constexpr int maxBytes=256*1024;
bool verify(const QByteArray &payload,const QByteArray &signature);
Data::List cached();
// For network workers only. Never invoked by an offline query.
void refresh(const QString &route="system");
}
