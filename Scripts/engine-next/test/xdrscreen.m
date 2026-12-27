// The screen as a MacBook Pro's: XDR_NOW and XDR_MOST are the extra range it says it has now and at most.
#import <AppKit/AppKit.h>
#import <objc/runtime.h>
static CGFloat now(id s, SEL c) { return atof(getenv("XDR_NOW")); }
static CGFloat most(id s, SEL c) { return atof(getenv("XDR_MOST")); }
__attribute__((constructor)) static void set(void) {
    if (!getenv("XDR_NOW")) return;
    method_setImplementation(class_getInstanceMethod(NSScreen.class, @selector(maximumExtendedDynamicRangeColorComponentValue)), (IMP)now);
    method_setImplementation(class_getInstanceMethod(NSScreen.class, @selector(maximumPotentialExtendedDynamicRangeColorComponentValue)), (IMP)most);
}
