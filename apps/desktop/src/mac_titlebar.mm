#import <AppKit/AppKit.h>

#include "mac_titlebar.hpp"

#include <QEvent>
#include <QGuiApplication>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>

#include <array>
#include <cmath>

namespace {

constexpr std::array window_buttons{NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton};

class MacTitleBarAlignment final : public QObject {
  public:
    MacTitleBarAlignment(QQuickWindow* window, QQuickItem* title_bar)
        : QObject(window), window_(window), title_bar_(title_bar) {
        window_->installEventFilter(this);
        const auto update = [this] { scheduleAlignment(); };
        connect(window_, &QWindow::screenChanged, this, update);
        connect(window_, &QWindow::safeAreaMarginsChanged, this, update);
        connect(title_bar_, &QQuickItem::yChanged, this, update);
        connect(title_bar_, &QQuickItem::heightChanged, this, update);
        // AppKit can lay out these views again without a Qt resize or state change.
        frame_observer_ = [NSNotificationCenter.defaultCenter
            addObserverForName:NSViewFrameDidChangeNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification* notice) {
            for (NSButton* button : aligned_buttons_) {
                if (button && button == notice.object) {
                    scheduleAlignment();
                    break;
                }
            }
        }];
        scheduleAlignment();
    }

    ~MacTitleBarAlignment() override {
        [NSNotificationCenter.defaultCenter removeObserver:frame_observer_];
    }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == window_) {
            switch (event->type()) {
            case QEvent::Show:
            case QEvent::Resize:
            case QEvent::WindowActivate:
            case QEvent::WindowStateChange:
            case QEvent::WinIdChange:
                scheduleAlignment();
                break;
            default:
                break;
            }
        }
        return QObject::eventFilter(watched, event);
    }

  private:
    void scheduleAlignment() {
        if (alignment_pending_) {
            return;
        }
        alignment_pending_ = true;
        QTimer::singleShot(0, this, [this] {
            alignNativeButtons();
            alignment_pending_ = false;
        });
    }

    void alignNativeButtons() {
        if (!window_ || !title_bar_ || title_bar_->height() <= 0 || !window_->isVisible()
            || window_->visibility() == QWindow::FullScreen) {
            return;
        }
        NSView* const qt_view = reinterpret_cast<NSView*>(window_->winId());
        NSWindow* const native_window = qt_view.window;
        if (native_window == nil) {
            return;
        }

        const qreal scene_y = title_bar_->mapToScene(QPointF(0, title_bar_->height() / 2)).y();
        const NSRect bounds = qt_view.bounds;
        const NSPoint center_in_view = NSMakePoint(NSMidX(bounds), qt_view.isFlipped
            ? NSMinY(bounds) + scene_y : NSMaxY(bounds) - scene_y);
        const NSPoint center_in_window = [qt_view convertPoint:center_in_view toView:nil];

        for (std::size_t i = 0; i < window_buttons.size(); ++i) {
            NSButton* const button = [native_window standardWindowButton:window_buttons[i]];
            aligned_buttons_[i] = button;
            NSView* const container = button.superview;
            if (container == nil) {
                continue;
            }
            button.postsFrameChangedNotifications = YES;
            const NSPoint center = [container convertPoint:center_in_window fromView:nil];
            const NSRect frame = button.frame;
            if (std::abs(center.y - NSMidY(frame)) > 0.25) {
                [button setFrameOrigin:NSMakePoint(NSMinX(frame), center.y - NSHeight(frame) / 2)];
            }
        }
    }

    QPointer<QQuickWindow> window_;
    QPointer<QQuickItem> title_bar_;
    std::array<NSButton*, window_buttons.size()> aligned_buttons_{};
    id frame_observer_ = nil;
    bool alignment_pending_ = false;
};

} // namespace

void installMacTitleBarAlignment(QQuickWindow* window, QQuickItem* title_bar) {
    if (!window || !title_bar || QGuiApplication::platformName() != QStringLiteral("cocoa")) {
        return;
    }
    new MacTitleBarAlignment(window, title_bar);
}
