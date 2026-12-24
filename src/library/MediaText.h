#pragma once

#include "library/Database.h"

#include <QString>

namespace clipstudio::media_text {

void setLanguage(const QString& language);
QString shortDate(qint64 epochMs);
QString longDate(qint64 epochMs);
QString dayLabel(qint64 epochMs);
// Day and time, such as "Yesterday, 21:55".
QString dayAndTime(qint64 epochMs);
// Game or program the item was taken from; empty when unknown.
QString source(const MediaItem& item);
QString title(const MediaItem& item);
QString subtitle(const MediaItem& item);
bool matches(const MediaItem& item, const QString& query);

}
