// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantList>
#include <functional>

// The Model Context Protocol over stdin and stdout: an assistant can look for contacts, and nothing else.
namespace Mcp
{
// Asks the service. Nothing when it doesn't answer.
using Ask = std::function<QJsonDocument(const QString &method, const QVariantList &values)>;
QJsonObject answer(const QJsonObject &message, const Ask &ask); // empty when nothing is to be said
int serve();
}
