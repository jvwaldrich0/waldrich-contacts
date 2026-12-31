// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "answers.h"

#include <QCoreApplication>

class Service;

// The contacts for the search of the desktop. There are no recent ones: nobody writes down who was looked at.
class Finder : public Source
{
    Q_DECLARE_TR_FUNCTIONS(Finder)

public:
    explicit Finder(Service *service)
        : m_service(service)
    {
    }
    QList<RemoteAction> actions() const override;
    QList<Found> match(const QString &words, int most) const override;
    void run(const QString &id, const QString &action, const QString &token) override;

private:
    Service *const m_service;
};
