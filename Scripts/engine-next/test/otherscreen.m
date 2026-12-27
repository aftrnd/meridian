// Another screen, for as long as this runs, without Retina unless "hidpi": otherscreen <width> <height> <seconds> [main] [hidpi].
// "main" makes it the main one, for this time only.
#import <Cocoa/Cocoa.h>
@interface CGVirtualDisplayMode : NSObject
- (instancetype)initWithWidth:(unsigned)w height:(unsigned)h refreshRate:(double)r;
@end
@interface CGVirtualDisplaySettings : NSObject
@property unsigned hiDPI; @property (strong) NSArray *modes;
@end
@interface CGVirtualDisplayDescriptor : NSObject
@property unsigned vendorID, productID, serialNum, maxPixelsWide, maxPixelsHigh; @property CGSize sizeInMillimeters;
@property (strong) NSString *name; @property (strong) dispatch_queue_t queue; @property (copy) void (^terminationHandler)(id, id);
@end
@interface CGVirtualDisplay : NSObject
@property (readonly) unsigned displayID;
- (instancetype)initWithDescriptor:(CGVirtualDisplayDescriptor *)d;
- (BOOL)applySettings:(CGVirtualDisplaySettings *)s;
@end
int main(int argc, char **argv) { @autoreleasepool {
    unsigned w = atoi(argv[1]), h = atoi(argv[2]); int secs = atoi(argv[3]); BOOL makeMain = argc > 4 && !strcmp(argv[4], "main"), hi = argc > 5;
    CGVirtualDisplayDescriptor *d = [CGVirtualDisplayDescriptor new];
    d.name = @"Test screen"; d.vendorID = 0x1234; d.productID = 0x5678; d.serialNum = 1; d.maxPixelsWide = w; d.maxPixelsHigh = h;
    d.sizeInMillimeters = CGSizeMake(w * 0.27, h * 0.27); d.queue = dispatch_get_main_queue();
    CGVirtualDisplay *v = [[CGVirtualDisplay alloc] initWithDescriptor:d];
    CGVirtualDisplaySettings *s = [CGVirtualDisplaySettings new]; s.hiDPI = hi;
    s.modes = @[[[CGVirtualDisplayMode alloc] initWithWidth:hi ? w/2 : w height:hi ? h/2 : h refreshRate:60]];
    BOOL ok = [v applySettings:s];
    CGDirectDisplayID before = CGMainDisplayID();
    [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1]];
    if (makeMain) {
        CGDisplayConfigRef c; CGRect old = CGDisplayBounds(before);
        CGBeginDisplayConfiguration(&c);
        CGConfigureDisplayOrigin(c, v.displayID, 0, 0); CGConfigureDisplayOrigin(c, before, w, 0);
        CGError e = CGCompleteDisplayConfiguration(c, kCGConfigureForAppOnly);
        [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1]];
        printf("made main: %d (old %gx%g)\n", e, old.size.width, old.size.height);
    }
    CGDisplayModeRef m = CGDisplayCopyDisplayMode(v.displayID);
    printf("ok %d id %u mode %zux%zu points %zux%zu pixels, main display %u\n", ok, v.displayID, m ? CGDisplayModeGetWidth(m) : 0, m ? CGDisplayModeGetHeight(m) : 0, m ? CGDisplayModeGetPixelWidth(m) : 0, m ? CGDisplayModeGetPixelHeight(m) : 0, CGMainDisplayID());
    for (NSScreen *x in NSScreen.screens) printf("  %s %gx%g at %g,%g scale %g\n", x.localizedName.UTF8String, x.frame.size.width, x.frame.size.height, x.frame.origin.x, x.frame.origin.y, x.backingScaleFactor);
    fflush(stdout);
    [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:secs]];
} return 0; }
