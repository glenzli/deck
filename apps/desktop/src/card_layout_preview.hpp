//! A presentation-only view of the CardKit SVG for editing set-wide layouts.
#pragma once

#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

class CardLayoutPreview final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

  public:
    using QObject::QObject;
    Q_INVOKABLE QString
    source(const QString& svg, bool sharedFrame, const QStringList& templateTextSlots) const;
};
