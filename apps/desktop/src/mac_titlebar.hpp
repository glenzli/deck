//! macOS title-bar integration. The implementation keeps native window
//! controls vertically aligned with Deck's QML toolbar.

#pragma once

class QQuickItem;
class QQuickWindow;

void installMacTitleBarAlignment(QQuickWindow* window, QQuickItem* title_bar);
