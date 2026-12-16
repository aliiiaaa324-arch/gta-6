#import "PadTestView.h"

#include <cstring>

#include "PadProfile.h"
#import "Theme.h"

namespace gi = rt::gameinput_mac;
using via::app::PadFamily;

namespace {

constexpr CGFloat kW = 240, kH = 128;  // the drawing's own coordinate space; the view scales it to fit

UIColor* Hex(uint32_t rgb) { return [VIaTheme hex:rgb alpha:1]; }

void FillStroke(UIBezierPath* p, BOOL on, UIColor* active, UIColor* idle, UIColor* line) {
    [(on ? active : idle) setFill];
    [p fill];
    [line setStroke];
    p.lineWidth = 1;
    [p stroke];
}

void Text(NSString* s, CGPoint centre, CGFloat size, UIColor* color) {
    NSDictionary* a = @{NSFontAttributeName : [UIFont systemFontOfSize:size weight:UIFontWeightBold], NSForegroundColorAttributeName : color};
    const CGSize sz = [s sizeWithAttributes:a];
    [s drawAtPoint:CGPointMake(centre.x - sz.width / 2, centre.y - sz.height / 2) withAttributes:a];
}

}  // namespace

@implementation VIaPadTestView {
    VIaPadSample _s;
}

- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.backgroundColor = UIColor.clearColor;
        self.opaque = NO;
        self.contentMode = UIViewContentModeRedraw;
        self.isAccessibilityElement = NO;
        std::memset(&_s, 0, sizeof _s);
    }
    return self;
}

- (void)setSample:(VIaPadSample)s {
    if (std::memcmp(&s, &_s, sizeof s) == 0) return;
    _s = s;
    [self setNeedsDisplay];
}
- (void)setFamily:(NSInteger)family {
    if (_family == family) return;
    _family = family;
    [self setNeedsDisplay];
}
- (void)setConnected:(BOOL)connected {
    if (_connected == connected) return;
    _connected = connected;
    [self setNeedsDisplay];
}

- (void)drawRect:(CGRect)rect {
    CGContextRef ctx = UIGraphicsGetCurrentContext();
    const CGSize b = self.bounds.size;
    const CGFloat sc = MIN(b.width / kW, b.height / kH);
    CGContextSaveGState(ctx);
    CGContextTranslateCTM(ctx, (b.width - kW * sc) / 2, (b.height - kH * sc) / 2);
    CGContextScaleCTM(ctx, sc, sc);
    CGContextSetAlpha(ctx, _connected ? 1.0 : 0.38);

    const PadFamily fam = static_cast<PadFamily>(_family);
    const BOOL playstation = via::app::is_playstation(fam);
    const via::app::Labels& names = via::app::labels_for(fam);
    UIColor* line = Hex(0x3C4466);
    UIColor* idle = Hex(0x161B2E);
    UIColor* on = VIaTheme.accentB;
    UIColor* dim = Hex(0x6B7494);
    auto held = [&](uint32_t bit) { return (_s.buttons & bit) != 0; };

    // ---- triggers (analog) and bumpers
    for (int side = 0; side < 2; ++side) {
        const CGFloat x = side == 0 ? 22 : 162;
        const float v = side == 0 ? _s.lt : _s.rt;
        UIBezierPath* bar = [UIBezierPath bezierPathWithRoundedRect:CGRectMake(x, 1.5, 56, 8) cornerRadius:4];
        FillStroke(bar, NO, on, idle, line);
        if (v > 0.001f) {
            CGContextSaveGState(ctx);
            [bar addClip];
            [on setFill];
            const CGFloat w = 56 * MIN(v, 1.0f);
            UIRectFill(CGRectMake(side == 0 ? x : x + 56 - w, 1.5, w, 8));  // each bar grows from its outer end
            CGContextRestoreGState(ctx);
        }
        // The label sits at the outer end, so it turns dark as soon as the fill has started under it.
        Text(@(side == 0 ? names.left_trigger : names.right_trigger), CGPointMake(x + (side == 0 ? 9 : 47), 5.5), 5.5,
             v > 0.15f ? Hex(0x0B1020) : dim);
        UIBezierPath* bump = [UIBezierPath bezierPathWithRoundedRect:CGRectMake(x - 4, 13, 64, 9) cornerRadius:4.5];
        FillStroke(bump, held(side == 0 ? gi::btn::LeftShoulder : gi::btn::RightShoulder), on, idle, line);
        Text(@(side == 0 ? names.button[10] : names.button[11]), CGPointMake(x + 28, 17.5), 5.5,
             held(side == 0 ? gi::btn::LeftShoulder : gi::btn::RightShoulder) ? Hex(0x0B1020) : dim);
    }

    // ---- body
    UIBezierPath* body = [UIBezierPath bezierPathWithRoundedRect:CGRectMake(10, 25, 220, 98) cornerRadius:44];
    FillStroke(body, NO, on, Hex(0x0F1424), line);

    // ---- d-pad
    const CGPoint dc = CGPointMake(52, 54);
    const struct { CGRect r; uint32_t bit; } arms[] = {
        {CGRectMake(dc.x - 5, dc.y - 17, 10, 12), gi::btn::Up},   {CGRectMake(dc.x - 5, dc.y + 5, 10, 12), gi::btn::Down},
        {CGRectMake(dc.x - 17, dc.y - 5, 12, 10), gi::btn::Left}, {CGRectMake(dc.x + 5, dc.y - 5, 12, 10), gi::btn::Right}};
    for (const auto& a : arms) FillStroke([UIBezierPath bezierPathWithRoundedRect:a.r cornerRadius:3], held(a.bit), on, idle, line);
    FillStroke([UIBezierPath bezierPathWithRect:CGRectMake(dc.x - 5, dc.y - 5, 10, 10)], NO, on, idle, line);

    // ---- face buttons
    const CGPoint fc = CGPointMake(188, 54);
    struct Face { CGPoint at; uint32_t bit; uint32_t colour; const char* letter; int shape; };
    const Face faces[] = {
        {CGPointMake(fc.x, fc.y + 14), gi::btn::A, playstation ? 0x6AA9FFu : 0x4ADE9Au, "A", 0},  // bottom: Cross
        {CGPointMake(fc.x + 14, fc.y), gi::btn::B, 0xFF6B6Bu, "B", 1},  // right: Circle
        {CGPointMake(fc.x - 14, fc.y), gi::btn::X, playstation ? 0xFF8AD8u : 0x6AA9FFu, "X", 2},  // left: Square
        {CGPointMake(fc.x, fc.y - 14), gi::btn::Y, playstation ? 0x4ADE9Au : 0xF5C542u, "Y", 3},  // top: Triangle
    };
    for (const Face& f : faces) {
        const BOOL down = held(f.bit);
        UIColor* c = Hex(f.colour);
        UIBezierPath* disc = [UIBezierPath bezierPathWithOvalInRect:CGRectMake(f.at.x - 8, f.at.y - 8, 16, 16)];
        FillStroke(disc, down, c, idle, line);
        UIColor* glyph = down ? Hex(0x0B1020) : c;
        if (playstation) {
            UIBezierPath* g = [UIBezierPath bezierPath];
            g.lineWidth = 1.5;
            g.lineCapStyle = kCGLineCapRound;
            g.lineJoinStyle = kCGLineJoinRound;
            switch (f.shape) {
                case 0:
                    [g moveToPoint:CGPointMake(f.at.x - 3.4, f.at.y - 3.4)], [g addLineToPoint:CGPointMake(f.at.x + 3.4, f.at.y + 3.4)];
                    [g moveToPoint:CGPointMake(f.at.x + 3.4, f.at.y - 3.4)], [g addLineToPoint:CGPointMake(f.at.x - 3.4, f.at.y + 3.4)];
                    break;
                case 1: g = [UIBezierPath bezierPathWithOvalInRect:CGRectMake(f.at.x - 3.6, f.at.y - 3.6, 7.2, 7.2)]; break;
                case 2: g = [UIBezierPath bezierPathWithRect:CGRectMake(f.at.x - 3.4, f.at.y - 3.4, 6.8, 6.8)]; break;
                default:
                    [g moveToPoint:CGPointMake(f.at.x, f.at.y - 4)], [g addLineToPoint:CGPointMake(f.at.x + 3.8, f.at.y + 3)];
                    [g addLineToPoint:CGPointMake(f.at.x - 3.8, f.at.y + 3)], [g closePath];
                    break;
            }
            g.lineWidth = 1.5;
            [glyph setStroke];
            [g stroke];
        } else {
            Text(@(f.letter), f.at, 9, glyph);
        }
    }

    // ---- menu buttons (View on the left, Menu on the right), the home button, the touchpad
    const BOOL view = held(gi::btn::View), menu = held(gi::btn::Menu);
    if (playstation) {
        FillStroke([UIBezierPath bezierPathWithRoundedRect:CGRectMake(78, 33, 6, 14) cornerRadius:3], view, on, idle, line);
        FillStroke([UIBezierPath bezierPathWithRoundedRect:CGRectMake(156, 33, 6, 14) cornerRadius:3], menu, on, idle, line);
        UIBezierPath* pad = [UIBezierPath bezierPathWithRoundedRect:CGRectMake(88, 30, 64, 34) cornerRadius:7];
        FillStroke(pad, NO, on, idle, line);
        if (_s.touchpadClick) {
            [[on colorWithAlphaComponent:0.35] setFill];
            [pad fill];
        }
        for (int i = 0; i < 2; ++i) {
            if (!_s.finger[i].active) continue;
            const CGPoint p = CGPointMake(120 + _s.finger[i].x * 28, 47 - _s.finger[i].y * 14);
            [(i == 0 ? on : Hex(0xFF8AD8)) setFill];
            [[UIBezierPath bezierPathWithOvalInRect:CGRectMake(p.x - 3.5, p.y - 3.5, 7, 7)] fill];
        }
        FillStroke([UIBezierPath bezierPathWithOvalInRect:CGRectMake(115, 72, 10, 10)], _s.guide, on, idle, line);
    } else {
        FillStroke([UIBezierPath bezierPathWithOvalInRect:CGRectMake(97, 41, 9, 9)], view, on, idle, line);
        FillStroke([UIBezierPath bezierPathWithOvalInRect:CGRectMake(134, 41, 9, 9)], menu, on, idle, line);
        FillStroke([UIBezierPath bezierPathWithOvalInRect:CGRectMake(112, 32, 16, 16)], _s.guide, on, idle, line);
    }

    // ---- sticks: the ring is the gate, the knob follows the value the title gets
    const struct { CGPoint c; float x, y; uint32_t click; } sticks[] = {{CGPointMake(88, 96), _s.lx, _s.ly, gi::btn::LeftThumb},
                                                                      {CGPointMake(152, 96), _s.rx, _s.ry, gi::btn::RightThumb}};
    for (const auto& st : sticks) {
        FillStroke([UIBezierPath bezierPathWithOvalInRect:CGRectMake(st.c.x - 17, st.c.y - 17, 34, 34)], NO, on, idle, line);
        const CGPoint k = CGPointMake(st.c.x + st.x * 9, st.c.y - st.y * 9);
        FillStroke([UIBezierPath bezierPathWithOvalInRect:CGRectMake(k.x - 9, k.y - 9, 18, 18)], held(st.click), on, Hex(0x222A47), line);
    }
    CGContextRestoreGState(ctx);
}
@end
