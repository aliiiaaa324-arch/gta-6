#import "CodeChangesViewController.h"

#import "CodeDesk.h"
#import "Components.h"
#import "DeviceFacts.h"
#import "LogBuffer.h"

using namespace via::app;

static const size_t kAround = 3, kLongest = 3000;  // lines

@interface VIaCodeChangesViewController () <UITableViewDataSource, UITableViewDelegate>
@end

@implementation VIaCodeChangesViewController {
    CodeRef _ref;
    NSString* _text;
    void (^_openLine)(size_t);
    std::vector<ShownLine> _lines;
    std::string _mine;  // the version that was taken back on this screen
    UITableView* _table;
    UILabel *_counts, *_state;
    VIaGradientButton* _back;
}

- (instancetype)initWithCode:(const CodeRef&)ref text:(NSString*)text openLine:(void (^)(size_t))openLine {
    if (!(self = [super initWithNibName:nil bundle:nil])) return nil;
    _ref = ref;
    _text = [text copy];
    _openLine = [openLine copy];
    self.title = ref.kind == CodeRef::Kind::Setting ? @"Engine settings" : ns_of(ref.name);
    return self;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = VIaTheme.background;
    _counts = [UILabel new];
    _counts.font = [VIaTheme mono:15];
    _state = [VIaRows caption:@""];
    _table = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStylePlain];
    _table.dataSource = self;
    _table.delegate = self;
    _table.backgroundColor = [VIaTheme hex:0x05070C alpha:1];
    _table.separatorStyle = UITableViewCellSeparatorStyleNone;
    __weak VIaCodeChangesViewController* weak = self;
    _back = [VIaGradientButton buttonWithTitle:@"Back to the original" symbol:@"arrow.counterclockwise" style:VIaButtonStyleSecondary tapped:^(UIView*) { [weak backTapped]; }];
    _back.hidden = _text != nil;
    UIStackView* head = [[UIStackView alloc] initWithArrangedSubviews:@[ _counts, _state ]];
    head.axis = UILayoutConstraintAxisVertical;
    head.spacing = 3;
    UIStackView* all = [[UIStackView alloc] initWithArrangedSubviews:@[ head, _table, _back ]];
    all.axis = UILayoutConstraintAxisVertical;
    all.spacing = 10;
    all.layoutMargins = UIEdgeInsetsMake(10, 0, 10, 0);
    all.layoutMarginsRelativeArrangement = YES;
    all.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:all];
    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [all.topAnchor constraintEqualToAnchor:g.topAnchor],
        [all.bottomAnchor constraintEqualToAnchor:g.bottomAnchor],
        [all.leadingAnchor constraintEqualToAnchor:g.leadingAnchor],
        [all.trailingAnchor constraintEqualToAnchor:g.trailingAnchor],
    ]];
    head.layoutMargins = UIEdgeInsetsMake(0, 16, 0, 16);
    head.layoutMarginsRelativeArrangement = YES;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(reload) name:VIaCodeDeskDidChange object:nil];
    [self reload];
}

- (void)reload {
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    std::string before, now = std_of(_text), error;
    if (![desk readOriginal:_ref text:&before error:&error] || (!_text && ![desk readCurrent:_ref text:&now error:&error])) return [self say:ns_of(error) ok:NO];
    const CodeChanges changes = changes_between(before, now);
    _lines = shown_changes(before, now, changes, kAround, kLongest);
    NSMutableAttributedString* counts = [NSMutableAttributedString new];
    const auto count = [&](NSString* sign, size_t n, UIColor* colour) {
        [counts appendAttributedString:[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@"%@%zu  ", sign, n] attributes:@{NSForegroundColorAttributeName : colour}]];
    };
    count(@"+", changes.added, VIaTheme.ok);
    count(@"\u2212", changes.removed, VIaTheme.bad);
    _counts.attributedText = counts;
    [_table reloadData];
    const CodeState state = [desk stateOf:_ref];
    if (_text) [self say:@"Your text as it is now, against the original" ok:YES];
    else if (!state.changed) [self say:@"This is the original" ok:YES];
    else if (state.left_out.empty()) [self say:[@"Used " stringByAppendingString:[desk whenUsed:_ref.kind]] ok:YES];
    else [self say:[@"Not used: " stringByAppendingString:ns_of(state.left_out)] ok:NO];
    [self nameButton:state.changed || _mine.empty() ? @"Back to the original" : @"Put my changes back"];
    _back.enabled = state.changed || !_mine.empty();
}

- (void)nameButton:(NSString*)title {
    UIButtonConfiguration* c = _back.configuration;
    c.title = title;
    _back.configuration = c;
}

- (void)say:(NSString*)sentence ok:(BOOL)ok {
    _state.text = sentence;
    _state.textColor = ok ? VIaTheme.textSecondary : VIaTheme.warn;
}

- (void)backTapped {
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    __weak VIaCodeChangesViewController* weak = self;
    void (^said)(NSString*, BOOL) = ^(NSString* sentence, BOOL ok) { [weak say:sentence ok:ok]; };
    const CodeRef ref = _ref;
    std::string error;
    if ([desk stateOf:ref].changed) {
        if (![desk readCurrent:ref text:&_mine error:&error] || ![desk takeBack:ref error:&error]) return [self say:ns_of(error) ok:NO];
        [VIaLog add:@"%@ is the original again", self.title];
        return [desk useNow:ref.kind said:said];
    }
    const std::string mine = _mine;
    _back.enabled = NO;
    [desk check:ref text:mine done:^(const CodeCheck& c) {
        std::string why;
        if (![desk save:ref text:mine compiles:c.ok error:&why]) return said(ns_of(why), NO);
        [desk useNow:ref.kind said:said];
    }];
}

#pragma mark - the lines

- (NSInteger)tableView:(UITableView*)t numberOfRowsInSection:(NSInteger)s { return static_cast<NSInteger>(_lines.size()); }

- (UITableViewCell*)tableView:(UITableView*)t cellForRowAtIndexPath:(NSIndexPath*)at {
    static NSMutableParagraphStyle* style;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        style = [NSMutableParagraphStyle new];
        style.lineBreakMode = NSLineBreakByCharWrapping;
        style.headIndent = std::ceil([@"00000 + " sizeWithAttributes:@{NSFontAttributeName : [VIaTheme mono:12]}].width);
    });
    const ShownLine& l = _lines[static_cast<size_t>(at.row)];
    const bool added = l.kind == ShownLine::Kind::Added, removed = l.kind == ShownLine::Kind::Removed, gap = l.kind == ShownLine::Kind::Gap;
    UITableViewCell* cell = [t dequeueReusableCellWithIdentifier:@"line"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"line"];
    NSMutableAttributedString* s = [NSMutableAttributedString new];
    const auto put = [&](NSString* text, UIColor* colour) {
        [s appendAttributedString:[[NSAttributedString alloc] initWithString:text attributes:@{NSFontAttributeName : [VIaTheme mono:12], NSForegroundColorAttributeName : colour, NSParagraphStyleAttributeName : style}]];
    };
    UIColor* colour = added ? VIaTheme.ok : removed ? VIaTheme.bad : VIaTheme.textSecondary;
    put(gap ? @"      \u22EF" : [NSString stringWithFormat:@"%5zu ", l.line], VIaTheme.textSecondary);
    if (!gap) put(added ? @"+ " : removed ? @"\u2212 " : @"  ", colour), put(ns_of(l.text), VIaTheme.textPrimary);
    UIListContentConfiguration* c = [UIListContentConfiguration cellConfiguration];
    c.attributedText = s;
    c.directionalLayoutMargins = NSDirectionalEdgeInsetsMake(1.5, 6, 1.5, 6);
    cell.contentConfiguration = c;
    cell.backgroundColor = added || removed ? [colour colorWithAlphaComponent:0.2] : UIColor.clearColor;
    cell.accessibilityLabel = [NSString stringWithFormat:@"%@, line %zu: %@", added ? @"New" : removed ? @"Gone" : @"Same", l.line, ns_of(l.text)];
    return cell;
}

- (void)tableView:(UITableView*)t didSelectRowAtIndexPath:(NSIndexPath*)at {
    [t deselectRowAtIndexPath:at animated:YES];
    size_t line = 1;  // in the changed text: of a line that is gone, the one before it
    for (size_t i = 0; i <= static_cast<size_t>(at.row); ++i)
        if (_lines[i].kind == ShownLine::Kind::Same || _lines[i].kind == ShownLine::Kind::Added) line = _lines[i].line;
    _openLine(line);
}

@end
