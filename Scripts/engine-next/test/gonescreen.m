// What macOS answers when a display was taken away a moment ago: it is still listed, and has no mode.
#include <CoreGraphics/CoreGraphics.h>
static CGDisplayModeRef no_mode(CGDirectDisplayID d) { return CGDisplayIsMain(d) || d == kCGDirectMainDisplay ? CGDisplayCopyDisplayMode(d) : NULL; }
__attribute__((used, section("__DATA,__interpose"))) static struct { const void *a, *b; } in[] = {{ (void *)no_mode, (void *)CGDisplayCopyDisplayMode }};
