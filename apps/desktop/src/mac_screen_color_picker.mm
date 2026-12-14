#import <AppKit/AppKit.h>

#include "screen_color_picker.hpp"
#include <QColor>
#include <QPointer>

void ScreenColorPicker::start() {
    if (!available() || active_)
        return;
    active_ = true;
    emit activeChanged();
    const QPointer<ScreenColorPicker> picker(this);
    auto* sampler = [[[NSColorSampler alloc] init] autorelease];
    [sampler showSamplerWithSelectionHandler:^(NSColor* selected) {
      if (!picker)
          return;
      auto* rgb = [selected colorUsingColorSpace:[NSColorSpace sRGBColorSpace]];
      const auto hex =
          rgb ? QColor::fromRgbF(rgb.redComponent, rgb.greenComponent, rgb.blueComponent)
                    .name(QColor::HexRgb)
                    .toUpper()
              : QString{};
      picker->finish(hex);
    }];
}
