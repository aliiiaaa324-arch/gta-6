#import "ShaderCard.h"

#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "Shaders.h"

using via::app::count_text;
using via::app::ns_of;
using via::app::OwnShaders;

static bool Left(const OwnShaders& s) { return s.state == OwnShaders::State::Listed && s.made + s.refused < s.all; }

@implementation VIaShaderCard {
    UILabel *_count, *_note;
    UIProgressView* _bar;
    NSTimer* _timer;
}

+ (BOOL)needed { return Left([VIaShaders.shared state]); }

- (instancetype)init {
    if (!(self = [super initWithTitle:@"Shaders" symbol:@"cube.transparent"])) return nil;
    _count = [UILabel new];
    _count.font = [VIaTheme font:17 weight:UIFontWeightSemibold];
    _count.textColor = VIaTheme.textPrimary;
    _bar = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
    _bar.progressTintColor = VIaTheme.accentB;
    _bar.trackTintColor = VIaTheme.cardRaised;
    _note = [VIaRows caption:@""];
    const BOOL paused = VIaShaders.shared.paused;
    VIaGradientButton* button = [VIaGradientButton buttonWithTitle:paused ? @"Go on" : @"Pause" symbol:paused ? @"play.fill" : @"pause.fill" style:VIaButtonStyleSecondary
                                                            tapped:^(UIView*) { VIaShaders.shared.paused = !paused; }];
    for (UIView* v in @[ _count, _bar, _note, button ]) [self.stack addArrangedSubview:v];
    [self show];
    return self;
}

- (void)didMoveToWindow {
    [super didMoveToWindow];
    [_timer invalidate];
    __weak VIaShaderCard* weak = self;
    _timer = self.window ? [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer*) { [weak show]; }] : nil;
}

- (void)show {
    const OwnShaders s = [VIaShaders.shared state];
    _count.text = [NSString stringWithFormat:@"%@ of %@ ready", ns_of(count_text(s.made)), ns_of(count_text(s.all))];
    _bar.progress = s.all ? static_cast<float>(s.made + s.refused) / static_cast<float>(s.all) : 0;
    NSString* left = [VIaShaders.shared timeLeft];
    if (s.making) {
        _note.text = [NSString stringWithFormat:@"%@You can play now. What is not ready is made while you play, and until then it is missing in the picture or the picture waits for it.",
                                                left ? [NSString stringWithFormat:@"About %@ left at this speed, with the app open. ", left] : @"The app makes them while it is open. "];
    } else if (!s.error.empty()) {
        _note.text = [NSString stringWithFormat:@"This stopped: %@.", ns_of(s.error)];
    } else {
        _note.text = VIaShaders.shared.paused ? @"Paused. The game still gets the ones it asks for." : @"The phone is hot. This goes on when it has cooled down.";
    }
}

@end
