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
#include <cmath>
#include <ctime>
#include <algorithm>
#include <vector>
#include <initializer_list>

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

static CAShapeLayer* spectrum(CALayer* layer) {
    if ([layer.name isEqualToString:@"ibenji spectrum"])
        return (CAShapeLayer*)layer.sublayers.lastObject;
    for (CALayer* child in layer.sublayers)
        if (auto* found = spectrum(child)) return found;
    return nil;
}
static CAShapeLayer* plotInView(NSView* v) {
    if (auto* found=spectrum(v.layer))return found;
    for(NSView* child in v.subviews)
        if(auto* found=plotInView(child))return found;
    return nil;
}
static OSStatus tone(void*,AudioUnitRenderActionFlags*,const AudioTimeStamp* t,UInt32,UInt32 n,AudioBufferList* b) {
    for (unsigned k=0;k<b->mNumberBuffers;++k) {
        auto& buf=b->mBuffers[k];
        if (!buf.mData) return kAudio_ParamError;
        for (unsigned i=0;i<n*buf.mNumberChannels;++i)
            ((float*)buf.mData)[i] = (.5f+.25f*std::sin(t->mSampleTime*.00045))*std::sin((t->mSampleTime+i/buf.mNumberChannels)*.007);
    }
    return noErr;
}
static int stress(AudioComponent comp,Class cls,int count,bool baseline) {
    AudioUnit units[3]{};
    NSMutableArray<NSWindow*>* windows=[NSMutableArray array];
    for(int k=0;k<count;k++) {
        if(AudioComponentInstanceNew(comp,&units[k])!=noErr)return 20;
        AURenderCallbackStruct cb{tone,nullptr};
        if(AudioUnitSetProperty(units[k],kAudioUnitProperty_SetRenderCallback,kAudioUnitScope_Input,0,&cb,sizeof(cb))!=noErr)return 21;
        if(AudioUnitInitialize(units[k])!=noErr)return 22;
        id builder=[[cls alloc]init];
        NSView* v=[builder uiViewForAudioUnit:units[k] withSize:NSMakeSize(960,540)];
        if(!v)return 23;
        NSWindow* w=[[NSWindow alloc]initWithContentRect:v.bounds styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        w.contentView=v;
        [w setFrameOrigin:NSMakePoint(10+60*k,10+50*k)];
        [w orderFrontRegardless];
        [windows addObject:w];
    }
    AudioTimeStamp ts{};ts.mFlags=kAudioTimeStampSampleTimeValid;
    float l[512]{},r[512]{};
    struct Buffers{UInt32 n;AudioBuffer b[2];};
    int changed[3]{};
    CGPathRef paths[3]{};
    auto start=CFAbsoluteTimeGetCurrent();
    int frames=0;
    const auto cpu = std::clock();
    std::vector<double> gaps;
    auto last = start;
    while (CFAbsoluteTimeGetCurrent()-start < 5.) @autoreleasepool {
        auto due=(CFAbsoluteTimeGetCurrent()-start)*44100;
        while(ts.mSampleTime<=due) {
        for(int k=0;k<count;k++){
            AudioUnitRenderActionFlags flags=0;
            Buffers buf{2,{{1,sizeof(l),l},{1,sizeof(r),r}}};
            auto status=AudioUnitRender(units[k],&flags,&ts,0,512,(AudioBufferList*)&buf);
            if(status){printf("AU render status %d\n",(int)status);return 24;}
        }
        ts.mSampleTime+=512;
        }
        [[NSRunLoop currentRunLoop]runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.004]];
        auto now=CFAbsoluteTimeGetCurrent();
        gaps.push_back(1000.*(now-last));
        last=now;
        for(int k=0;k<count;k++){
            auto path=plotInView(windows[k].contentView).path;
            if(path && paths[k]!=path){
                if(paths[k]) CGPathRelease(paths[k]);
                paths[k]=CGPathRetain(path);
                ++changed[k];
            }
        }
        ++frames;
    }
    double elapsed=CFAbsoluteTimeGetCurrent()-start;
    double load=100.*(std::clock()-cpu)/CLOCKS_PER_SEC/elapsed;
    std::sort(gaps.begin(),gaps.end());
    printf("Perf %s %d windows: CPU %.2f%%, loop p95 %.2f ms p99 %.2f ms worst %.2f ms, %.2f seconds\n",baseline?"1.0.2":"1.0.3",count,load,gaps[gaps.size()*95/100],gaps[gaps.size()*99/100],gaps.back(),elapsed);
    for(int k=0;k<count;k++) {
        printf("Spectrum test: %d windows, index %d, %d paths in %.3f s, %.1f updates/s\n",count,k,changed[k],elapsed,changed[k]/elapsed);
        if(paths[k])CGPathRelease(paths[k]);
        if(!baseline && changed[k]<3)return 25;
        [windows[k] orderOut:nil];
        windows[k].contentView=nil;
        AudioUnitUninitialize(units[k]);
        AudioComponentInstanceDispose(units[k]);
    }
    return 0;
}

int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc < 2) return 1;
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
        for(int n : {1,3}) {
            if (int result=stress(comp,cls,n,argc>2)) return result;
        }
        std::puts(gpu ? "AU editor opened 10 times with CAMetalLayer" :
                        "AU editor opened 10 times. No Metal device, GPU layer check skipped.");
    }
}
