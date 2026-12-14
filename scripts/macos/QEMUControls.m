// Accessory for Espressif QEMU's SDL window. Fishery forwards button and keyboard actions to UART.
#import <AppKit/AppKit.h>

// SDL pumps AppKit events on QEMU's main thread. NSButton's synchronous
// mouse tracking stalls emulation long enough to trip the ESP32 watchdog.
@interface FisheryButton : NSButton
@property(nonatomic, strong) NSTimer *holdTimer;
@property(nonatomic) BOOL trackingPress;
@property(nonatomic) BOOL held;
@property(nonatomic) BOOL keyboardPress;
- (void)beginPress:(BOOL)keyboard;
- (void)endPress;
- (void)cancelPress;
@end

@implementation FisheryButton
- (void)cancelPress {
    [self.holdTimer invalidate];
    self.holdTimer = nil;
    self.trackingPress = NO;
    self.keyboardPress = NO;
    [self highlight:NO];
}

- (void)mouseDown:(NSEvent *)event {
    [self beginPress:NO];
}

- (void)beginPress:(BOOL)keyboard {
    if (!self.enabled || self.trackingPress) return;
    self.keyboardPress = keyboard;
    self.trackingPress = YES;
    self.held = NO;
    [self highlight:YES];
    if (self.tag != 1) {
        // Match GPIO and keyboard timing. Mouse-up only clears the highlight.
        self.held = YES;
        [self sendAction:self.action to:self.target];
        return;
    }
    self.holdTimer = [NSTimer scheduledTimerWithTimeInterval:0.55 repeats:NO block:^(NSTimer *timer) {
        if (self.highlighted) {
            self.held = YES;
            fprintf(stderr, "FISHERY_BUTTON HOLD\n");
        }
    }];
}

- (void)mouseDragged:(NSEvent *)event {
    if (!self.keyboardPress && self.trackingPress && !NSPointInRect([self convertPoint:event.locationInWindow fromView:nil], self.bounds))
        [self cancelPress];
}

- (void)mouseUp:(NSEvent *)event {
    if (self.keyboardPress) return;
    if (NSPointInRect([self convertPoint:event.locationInWindow fromView:nil], self.bounds))
        [self endPress];
    else
        [self cancelPress];
}

- (void)endPress {
    BOOL tap = self.trackingPress && !self.held && self.enabled;
    [self cancelPress];
    if (tap) [self sendAction:self.action to:self.target];
}
@end

@interface FisheryControls : NSTitlebarAccessoryViewController
@property(nonatomic, weak) FisheryButton *okButton;
@property(nonatomic, strong) id keyMonitor;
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
    [NSNotificationCenter.defaultCenter addObserver:controls selector:@selector(cancelInput:)
        name:NSWindowDidResignKeyNotification object:window];
    __weak FisheryControls *weakControls = controls;
    controls.keyMonitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown | NSEventMaskKeyUp
        handler:^NSEvent *(NSEvent *event) {
            FisheryControls *owner = weakControls;
            if (!owner || (event.window ?: NSApp.keyWindow) != owner.view.window) return event;
            return [owner handleKey:event];
        }];
}

- (NSEvent *)handleKey:(NSEvent *)event {
    // Release even if a modifier was pressed after the arrow.
    if (event.type == NSEventTypeKeyUp) {
        if (event.keyCode != 125 || !self.okButton.keyboardPress) return event;
        [self.okButton endPress];
        return nil;
    }
    if (event.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl | NSEventModifierFlagOption))
        return event;
    switch (event.keyCode) {
        case 123: fprintf(stderr, "FISHERY_BUTTON LEFT\n"); break;
        case 124: fprintf(stderr, "FISHERY_BUTTON RIGHT\n"); break;
        case 125:
            if (!event.isARepeat) [self.okButton beginPress:YES];
            break;
        case 36: fprintf(stderr, "FISHERY_BUTTON OK\n"); break;
        case 53: fprintf(stderr, "FISHERY_BUTTON HOLD\n"); break;
        default: return event;
    }
    return nil;
}

- (void)cancelInput:(NSNotification *)note {
    [self.okButton cancelPress];
}

- (void)dealloc {
    if (_keyMonitor) [NSEvent removeMonitor:_keyMonitor];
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
        FisheryButton *button = [FisheryButton buttonWithTitle:label target:self action:@selector(press:)];
        button.tag = row.arrangedSubviews.count;
        button.bezelStyle = NSBezelStyleRounded;
        [button.widthAnchor constraintEqualToConstant:38].active = YES;
        if (button.tag == 1) self.okButton = button;
        button.toolTip = @[@"←", @"↓ / Return · Hold ↓ or press Esc to go back", @"→"][button.tag];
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
