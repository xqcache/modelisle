#pragma once
#include "DraftFiles.h"

namespace DraftSources {
using namespace Data;
// Blocking worker API. Each row identifies one immutable payload, even when
// two variants share a quantization label. Only metadata is fetched here.
Map search(const Map &model, const QString &engine, QString query, const QString &route, bool offline=false);
// Positive acceptance is evidence only for the exact local launch combination.
QString evidenceKey(const Map &model,const QString &engine);
void recordAcceptance(QString &key,const Map &counters);
bool accepted(const Map &model,const QString &engine);
Map review(const Map &model, const Map &row);
}
