#include "screen_color_picker.hpp"
#include <QGuiApplication>

bool ScreenColorPicker::available() const {
    return QGuiApplication::platformName() == QStringLiteral("cocoa");
}

void ScreenColorPicker::finish(const QString& hex) {
    active_ = false;
    emit activeChanged();
    if (!hex.isEmpty())
        emit sampled(hex);
}

#if !defined(Q_OS_MACOS)
void ScreenColorPicker::start() {} // The color dialog offers its platform picker instead.
#endif
