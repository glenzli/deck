//! User-initiated sampling through the platform color picker.
#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

class ScreenColorPicker : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)

  public:
    using QObject::QObject;
    bool available() const;
    bool active() const {
        return active_;
    }
    Q_INVOKABLE void start();

  signals:
    void activeChanged();
    void sampled(const QString& hex);

  private:
    void finish(const QString& hex);
    bool active_ = false;
};
