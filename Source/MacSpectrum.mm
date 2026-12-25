// The JUCE peer owns its Metal backing layer. Only the two live paths change
// during playback. These sublayers have no NSView and cannot take mouse focus.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#include <algorithm>
#include <cmath>

namespace lowpasss {
namespace {
struct TraceLayers {
    CAShapeLayer* edge = [CAShapeLayer layer];
    CAShapeLayer* fill = [CAShapeLayer layer];
    void attach(CALayer* parent, bool output) {
        edge.fillColor = nil;
        edge.strokeColor = [NSColor colorWithWhite:output ? .965 : .545 alpha:1].CGColor;
        edge.lineJoin = kCALineJoinRound;
        fill.fillColor = [NSColor colorWithWhite:1 alpha:output ? .115 : .060].CGColor;
        [parent addSublayer:fill];
        [parent addSublayer:edge];
    }
    void update(const float* trace, int n, CGRect bounds, bool down, CGFloat scale, bool output) {
        if (*std::max_element(trace, trace+n) < -86) {
            edge.path = nil;
            fill.path = nil;
            return;
        }
        edge.frame = fill.frame = bounds;
        edge.contentsScale = fill.contentsScale = scale;
        const CGFloat w = bounds.size.width, h = bounds.size.height;
        edge.lineWidth = (output ? 1.55 : 1.1) * w / 870.;
        auto path = CGPathCreateMutable();
        // Keep the edge path separate from the bottom and sides of the fill.
        for (int i = 0; i < n; ++i) {
            const CGFloat x = i*w/(n-1);
            const CGFloat y = -trace[i]*h/84.;
            if (i == 0) CGPathMoveToPoint(path, nullptr, x, down ? y : h-y);
            else CGPathAddLineToPoint(path, nullptr, x, down ? y : h-y);
        }
        auto outline = CGPathCreateCopy(path); edge.path = outline; CGPathRelease(outline);
        CGPathAddLineToPoint(path, nullptr, w, down ? h+1 : -1);
        CGPathAddLineToPoint(path, nullptr, 0, down ? h+1 : -1);
        CGPathCloseSubpath(path);
        fill.path = path;
        CGPathRelease(path);
    }
};
}
struct MacPlot {
    CALayer* container = [CALayer layer];
    TraceLayers input, output;
    MacPlot() {
        container.name = @"ibenji spectrum";
        container.masksToBounds = YES;
        input.attach(container, false);
        output.attach(container, true);
    }
    ~MacPlot() { [container removeFromSuperlayer]; }
};
void removePlot(MacPlot* plot) { delete plot; }
bool updatePlot(MacPlot*& plot, void* handle, float left, float top, float width, float height,
                const float* before, const float* after, int n, bool changed) {
    NSView* view = (__bridge NSView*)handle;
    CALayer* root = view.layer;
    if (!root || !view.window || width <= 0 || height <= 0) {
        if (plot) [plot->container removeFromSuperlayer];
        return false;
    }
    if (!plot) plot = new MacPlot;
    const auto frame = [view convertRectToLayer:NSMakeRect(left,top,width,height)];
    const auto scale = view.window.backingScaleFactor;
    auto layer = plot->container;
    if (!changed && layer.superlayer == root && CGRectEqualToRect(layer.frame,frame)
        && layer.contentsScale == scale) return true;
    const bool down = [view convertPointToLayer:NSMakePoint(0,1)].y > [view convertPointToLayer:NSZeroPoint].y;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    if (layer.superlayer != root) {
        [layer removeFromSuperlayer];
        [root addSublayer:layer];
    }
    layer.frame = frame;
    layer.contentsScale = scale;
    plot->input.update(before,n,layer.bounds,down,scale,false);
    plot->output.update(after,n,layer.bounds,down,scale,true);
    [CATransaction commit];
    return true;
}
} // namespace lowpasss
