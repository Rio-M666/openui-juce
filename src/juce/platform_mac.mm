#import <Cocoa/Cocoa.h>

#include <openui_juce/renderer_component.h>

namespace openui {

void activateNativeGuiApplication() {
    @autoreleasepool {
        NSApplication* app = [NSApplication sharedApplication];
        if (app == nil)
            return;
        if ([app activationPolicy] != NSApplicationActivationPolicyRegular)
            [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        if (@available(macOS 14.0, *)) {
            [app activate];
        } else {
           #pragma clang diagnostic push
           #pragma clang diagnostic ignored "-Wdeprecated-declarations"
            [app activateIgnoringOtherApps:YES];
           #pragma clang diagnostic pop
        }
        for (NSWindow* win in [app windows]) {
            if ([win isVisible] && [win canBecomeKeyWindow])
                [win makeKeyAndOrderFront:nil];
        }
    }
}

} // namespace openui
