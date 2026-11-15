#pragma once

#include <QByteArray>
#include <QJsonValue>
#include <QString>

namespace Wrangler
{
// Parses the first YAML document into a JSON-shaped tree (libyaml). Mappings become objects,
// sequences arrays, and every scalar a string. On failure returns Null and fills `error`.
QJsonValue parseYaml(const QByteArray &data, QString *error = nullptr);
} // namespace Wrangler
