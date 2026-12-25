// Run on a macOS GUI runner. Uses process-local registration, no AU installation.
// xcrun clang++ -std=c++20 -fobjc-arc -framework Cocoa -framework QuartzCore -framework Metal -framework AudioToolbox -framework AudioUnit MacEditorTest.mm -o MacEditorTest
// ./MacEditorTest /absolute/path/to/lowpasss.component
#import <Cocoa/Cocoa.h>
#import <AudioToolbox/AudioToolbox.h>
#import <AudioUnit/AudioUnit.h>
#import <AudioUnit/AUCocoaUIView.h>
#import <QuartzCore/QuartzCore.h>
#import <Metal/Metal.h>
#include <cstdio>

@interface NSObject (LowpasssViewTest)
- (NSView*)uiViewForAudioUnit:(AudioUnit)unit withSize:(NSSize)size;
@end

static bool hasMetal(NSView* v) {
    if ([v.layer isKindOfClass:[CAMetalLayer class]] && ((CAMetalLayer*)v.layer).device != nil)
        return true;
    for (NSView* child in v.subviews)
        if (hasMetal(child))
            return true;
    return false;
}

int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc != 2) return 1;
        [NSApplication sharedApplication];
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:argv[1]] isDirectory:YES];
        CFBundleRef bundle = CFBundleCreate(kCFAllocatorDefault, (__bridge CFURLRef)url);
        if (!bundle || !CFBundleLoadExecutable(bundle)) return 2;
        NSArray* entries = (__bridge NSArray*)CFBundleGetValueForInfoDictionaryKey(bundle, CFSTR("AudioComponents"));
        NSString* symbol = entries.firstObject[@"factoryFunction"];
        if (!symbol) return 3;
        auto factory = reinterpret_cast<AudioComponentFactoryFunction>(
            CFBundleGetFunctionPointerForName(bundle, (__bridge CFStringRef)symbol));
        if (!factory) return 4;
        AudioComponentDescription desc{ kAudioUnitType_Effect, 'LpsS', 'RlnM', 0, 0 };
        auto comp = AudioComponentRegister(&desc, CFSTR("Rainline Music: lowpasss"), 0x10000, factory);
        if (!comp) return 5;
        AudioUnit au = nullptr;
        if (AudioComponentInstanceNew(comp, &au) != noErr || !au) return 6;
        if (AudioUnitInitialize(au) != noErr) return 7;
        AudioUnitCocoaViewInfo info{};
        UInt32 size = sizeof(info);
        if (AudioUnitGetProperty(au, kAudioUnitProperty_CocoaUI, kAudioUnitScope_Global, 0, &info, &size) != noErr)
            return 8;
        Class cls = NSClassFromString((__bridge NSString*)info.mCocoaAUViewClass[0]);
        CFRelease(info.mCocoaAUViewClass[0]);
        CFRelease(info.mCocoaAUViewBundleLocation);
        if (!cls) return 9;
        bool gpu = MTLCreateSystemDefaultDevice() != nil;
        for (int i = 0; i < 10; ++i) {
            @autoreleasepool {
                id builder = [[cls alloc] init];
                NSView* view = [builder uiViewForAudioUnit:au withSize:NSMakeSize(880,495)];
                if (!view || NSIsEmptyRect(view.bounds)) return 10;
                NSWindow *window = [[NSWindow alloc] initWithContentRect:view.bounds styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
                [window setContentView:view];
                [view layoutSubtreeIfNeeded];
                if (gpu && !hasMetal(view)) return 11;
                [window setContentView:nil];
            }
        }
        AudioUnitUninitialize(au);
        if (AudioComponentInstanceDispose(au) != noErr) return 12;
        std::puts(gpu ? "AU editor opened 10 times with CAMetalLayer" :
                        "AU editor opened 10 times. No Metal device, GPU layer check skipped.");
    }
}
