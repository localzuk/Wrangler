// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "categorise/Yaml.h"

#include <QJsonArray>
#include <QJsonObject>

#include <yaml.h>

namespace Wrangler
{
namespace
{
constexpr int MaxDepth = 64;

QJsonValue convert(yaml_document_t *doc, yaml_node_t *node, int depth)
{
    if (!node || depth > MaxDepth) {
        return {};
    }
    switch (node->type) {
    case YAML_SCALAR_NODE:
        return QString::fromUtf8(reinterpret_cast<const char *>(node->data.scalar.value),
                                 qsizetype(node->data.scalar.length));
    case YAML_SEQUENCE_NODE: {
        QJsonArray arr;
        for (yaml_node_item_t *i = node->data.sequence.items.start; i < node->data.sequence.items.top; ++i) {
            arr.append(convert(doc, yaml_document_get_node(doc, *i), depth + 1));
        }
        return arr;
    }
    case YAML_MAPPING_NODE: {
        QJsonObject obj;
        for (yaml_node_pair_t *p = node->data.mapping.pairs.start; p < node->data.mapping.pairs.top; ++p) {
            const QJsonValue key = convert(doc, yaml_document_get_node(doc, p->key), depth + 1);
            if (key.isString()) {
                obj.insert(key.toString(), convert(doc, yaml_document_get_node(doc, p->value), depth + 1));
            }
        }
        return obj;
    }
    case YAML_NO_NODE:
        break;
    }
    return {};
}
} // namespace

QJsonValue parseYaml(const QByteArray &data, QString *error)
{
    yaml_parser_t parser;
    if (!yaml_parser_initialize(&parser)) {
        if (error) {
            *error = QStringLiteral("could not initialise the YAML parser");
        }
        return {};
    }
    yaml_parser_set_input_string(&parser, reinterpret_cast<const unsigned char *>(data.constData()),
                                 size_t(data.size()));

    yaml_document_t doc;
    QJsonValue result;
    if (yaml_parser_load(&parser, &doc)) {
        result = convert(&doc, yaml_document_get_root_node(&doc), 0);
        yaml_document_delete(&doc);
    } else if (error) {
        *error = QStringLiteral("line %1: %2")
                     .arg(parser.problem_mark.line + 1)
                     .arg(QString::fromUtf8(parser.problem ? parser.problem : "parse error"));
    }
    yaml_parser_delete(&parser);
    return result;
}
} // namespace Wrangler
