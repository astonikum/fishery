// Accessory for Espressif QEMU's SDL window. Fishery forwards clicks to UART.
#import <AppKit/AppKit.h>

// SDL pumps AppKit events on QEMU's main thread. NSButton's synchronous
// mouse tracking stalls emulation long enough to trip the ESP32 watchdog.
@interface FisheryButton : NSButton
@property(nonatomic, strong) NSTimer *holdTimer;
@property(nonatomic) BOOL trackingPress;
@property(nonatomic) BOOL held;
@end

@implementation FisheryButton
- (void)cancelPress {
    [self.holdTimer invalidate];
    self.holdTimer = nil;
    self.trackingPress = NO;
    [self highlight:NO];
}

- (void)mouseDown:(NSEvent *)event {
    if (!self.enabled) return;
    [self cancelPress];
    self.trackingPress = YES;
    self.held = NO;
    [self highlight:YES];
    if (self.tag != 1) return;
    self.holdTimer = [NSTimer scheduledTimerWithTimeInterval:0.55 repeats:NO block:^(NSTimer *timer) {
        if (self.highlighted) {
            self.held = YES;
            fprintf(stderr, "FISHERY_BUTTON HOLD\n");
        }
    }];
}

- (void)mouseDragged:(NSEvent *)event {
    if (self.trackingPress && !NSPointInRect([self convertPoint:event.locationInWindow fromView:nil], self.bounds))
        [self cancelPress];
}

- (void)mouseUp:(NSEvent *)event {
    BOOL tap = self.trackingPress && !self.held && self.enabled &&
               NSPointInRect([self convertPoint:event.locationInWindow fromView:nil], self.bounds);
    [self cancelPress];
    if (tap) [self sendAction:self.action to:self.target];
}
@end

@interface FisheryControls : NSTitlebarAccessoryViewController
@end

@implementation FisheryControls
+ (void)load {
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(attach:)
        name:NSWindowDidUpdateNotification object:nil];
}

+ (void)attach:(NSNotification *)note {
    NSWindow *window = note.object;
    if (!window.visible || [window isKindOfClass:NSPanel.class] || !(window.styleMask & NSWindowStyleMaskTitled)) return;
    for (id accessory in window.titlebarAccessoryViewControllers)
        if ([accessory isKindOfClass:self]) return;
    FisheryControls *controls = [self new];
    controls.layoutAttribute = NSLayoutAttributeBottom;
    [window addTitlebarAccessoryViewController:controls];
    for (NSString *name in @[NSWindowDidMoveNotification, NSWindowDidResizeNotification,
                             NSWindowDidMiniaturizeNotification, NSWindowDidDeminiaturizeNotification,
                             NSWindowDidChangeOcclusionStateNotification, NSWindowWillCloseNotification]) {
        [NSNotificationCenter.defaultCenter addObserver:controls selector:@selector(reportWindow:)
                                                  name:name object:window];
    }
    [controls reportWindow:note];
    [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:^NSEvent *(NSEvent *event) {
        if (event.window != controls.view.window ||
            (event.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl | NSEventModifierFlagOption))) return event;
        switch (event.keyCode) {
            case 123: fprintf(stderr, "FISHERY_BUTTON LEFT\n"); break;
            case 124: fprintf(stderr, "FISHERY_BUTTON RIGHT\n"); break;
            case 36: fprintf(stderr, "FISHERY_BUTTON OK\n"); break;
            case 53: fprintf(stderr, "FISHERY_BUTTON HOLD\n"); break;
            default: return event;
        }
        return nil;
    }];
}

- (void)reportWindow:(NSNotification *)note {
    NSWindow *window = note.object;
    if ([note.name isEqual:NSWindowWillCloseNotification] || window.miniaturized ||
        !window.visible) {
        fprintf(stderr, "FISHERY_WINDOW HIDDEN\n");
        return;
    }
    NSRect rect = [window convertRectToScreen:[window.contentView convertRect:window.contentView.bounds toView:nil]];
    fprintf(stderr, "FISHERY_WINDOW %.0f %.0f %.0f %.0f\n",
            rect.origin.x, rect.origin.y, rect.size.width, rect.size.height);
}

- (void)loadView {
    NSStackView *row = [NSStackView stackViewWithViews:@[]];
    row.spacing = 6;
    row.edgeInsets = NSEdgeInsetsMake(3, 4, 3, 4);
    for (NSString *label in @[@"◀", @"OK", @"▶"]) {
        NSButton *button = [FisheryButton buttonWithTitle:label target:self action:@selector(press:)];
        button.tag = row.arrangedSubviews.count;
        button.bezelStyle = NSBezelStyleRounded;
        [button.widthAnchor constraintEqualToConstant:38].active = YES;
        if (button.tag == 1) button.toolTip = @"Hold to go back";
        [row addArrangedSubview:button];
    }
    NSView *bar = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 135, 34)];
    row.translatesAutoresizingMaskIntoConstraints = NO;
    [bar addSubview:row];
    [row.centerXAnchor constraintEqualToAnchor:bar.centerXAnchor].active = YES;
    [row.centerYAnchor constraintEqualToAnchor:bar.centerYAnchor].active = YES;
    self.view = bar;
}

- (void)press:(NSButton *)sender {
    fprintf(stderr, "FISHERY_BUTTON %s\n", sender.tag == 0 ? "LEFT" : sender.tag == 1 ? "OK" : "RIGHT");
}
@end
