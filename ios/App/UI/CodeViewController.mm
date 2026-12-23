#import "CodeViewController.h"

#include <algorithm>

#import "CodeDesk.h"
#import "CodeTextView.h"
#import "Console.h"
#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "LogBuffer.h"
#import "Theme.h"

using namespace via::app;
using Kind = CodeRef::Kind;

static const size_t kNamesShown = 200;

static NSString* TitleOf(const CodeRef& ref) { return ref.kind == Kind::Setting ? @"Engine settings" : ns_of(ref.name); }

@interface VIaCodeListViewController : UITableViewController <UISearchResultsUpdating>
@property(nonatomic, copy, nullable) NSString* search;
@end

@interface VIaCodeEditorViewController : UIViewController <UITableViewDataSource, UITableViewDelegate>
- (instancetype)initWithCode:(const CodeRef&)ref;
@property(nonatomic, readonly) VIaCodeTextView* editor;
- (void)checkTapped;
- (void)saveTapped;
@end

@interface VIaCodeNavigationController : UINavigationController
@end

@implementation VIaCodeNavigationController
- (void)viewDidLoad {
    [super viewDidLoad];
    UINavigationBarAppearance* a = [UINavigationBarAppearance new];
    [a configureWithOpaqueBackground];
    a.backgroundColor = [VIaTheme hex:0x0F1320 alpha:1];
    a.titleTextAttributes = @{NSForegroundColorAttributeName : VIaTheme.textPrimary, NSFontAttributeName : [VIaTheme font:16 weight:UIFontWeightBold]};
    self.navigationBar.standardAppearance = self.navigationBar.scrollEdgeAppearance = self.navigationBar.compactAppearance = a;
    self.navigationBar.tintColor = VIaTheme.accentB;
    self.view.tintColor = VIaTheme.accentB;
    self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
}
- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    VIaConsole.small = YES;
}
- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    if (self.beingDismissed) VIaConsole.small = NO;
}
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskAllButUpsideDown; }
@end

// ---- opening

@implementation VIaCodeScreens

+ (nullable VIaCodeNavigationController*)navigation {  // the screens that are open, or new ones
    UIWindow* window = nil;
    for (UIWindow* w in ((UIWindowScene*)UIApplication.sharedApplication.connectedScenes.anyObject).windows)
        if ([w isKindOfClass:VIaConsoleWindow.class]) window = w;
    UIViewController* top = window.rootViewController;
    if (!top) return nil;
    for (;; top = top.presentedViewController) {
        if ([top isKindOfClass:VIaCodeNavigationController.class]) return (VIaCodeNavigationController*)top;
        if (!top.presentedViewController || top.presentedViewController.beingDismissed) break;
    }
    VIaCodeNavigationController* nav = [[VIaCodeNavigationController alloc] initWithRootViewController:[[VIaCodeListViewController alloc] initWithStyle:UITableViewStyleInsetGrouped]];
    nav.modalPresentationStyle = UIModalPresentationOverFullScreen;  // a game underneath stays on the screen and goes on
    nav.modalPresentationCapturesStatusBarAppearance = YES;
    [top presentViewController:nav animated:YES completion:nil];
    return nav;
}

+ (void)openList:(NSString*)search {
    if (![VIaDeveloperMode isDeveloperBuild]) return;
    VIaCodeNavigationController* nav = [self navigation];
    if (nav.viewControllers.count > 1) return;  // an open text may hold unsaved changes: it stays
    ((VIaCodeListViewController*)nav.viewControllers.firstObject).search = search;
}

+ (void)openCode:(const CodeRef&)wanted {
    if (![VIaDeveloperMode isDeveloperBuild]) return;
    CodeRef ref = wanted;
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    if (ref.kind == Kind::Shader) {  // a shader that is drawn with two texts opens at the first
        const auto& names = [desk shaderNames];
        if (std::find(names.begin(), names.end(), ref.name) == names.end()) ref.name += "/mesh";
    }
    VIaCodeNavigationController* nav = [self navigation];
    if (nav.viewControllers.count > 1) return [VIaLog warn:@"Close the text that is open first"];
    [nav pushViewController:[[VIaCodeEditorViewController alloc] initWithCode:ref] animated:NO];
}

#if TARGET_OS_SIMULATOR
+ (VIaCodeEditorViewController*)editorOnTop {
    UIViewController* top = [self navigation].topViewController;
    return [top isKindOfClass:VIaCodeEditorViewController.class] ? (VIaCodeEditorViewController*)top : nil;
}
+ (void)typeText:(NSString*)text { [[self editorOnTop].editor replaceText:text]; }
+ (void)press:(NSString*)button {
    if ([button isEqualToString:@"check"]) [[self editorOnTop] checkTapped];
    if ([button isEqualToString:@"save"]) [[self editorOnTop] saveTapped];
}
#endif
@end

// ---- the list

struct Row {
    CodeRef ref;
    NSString* title;
    NSString* detail;
    NSString* symbol;
    UIColor* colour;
};
struct Section {
    NSString* title;
    NSString* footer;
    std::vector<Row> rows;
};

@implementation VIaCodeListViewController {
    std::vector<Section> _sections;
    UISearchController* _searching;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"Code";
    self.definesPresentationContext = YES;
    self.view.backgroundColor = VIaTheme.background;
    self.tableView.separatorColor = VIaTheme.stroke;
    self.tableView.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
    self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc] initWithBarButtonSystemItem:UIBarButtonSystemItemDone target:self action:@selector(doneTapped)];
    _searching = [[UISearchController alloc] initWithSearchResultsController:nil];
    _searching.searchResultsUpdater = self;
    _searching.obscuresBackgroundDuringPresentation = NO;
    _searching.hidesNavigationBarDuringPresentation = NO;
    _searching.searchBar.placeholder = @"Settings and shaders by name";
    _searching.searchBar.autocapitalizationType = UITextAutocapitalizationTypeNone;
    _searching.searchBar.autocorrectionType = UITextAutocorrectionTypeNo;
    _searching.searchBar.text = _search;
    self.navigationItem.searchController = _searching;
    self.navigationItem.hidesSearchBarWhenScrolling = NO;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(reload) name:VIaCodeDeskDidChange object:nil];
    [self reload];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    [self reload];
}

- (void)doneTapped {
    _searching.active = NO;
    [self.navigationController.presentingViewController dismissViewControllerAnimated:YES completion:nil];
}

- (void)setSearch:(NSString*)search {
    _search = [search copy];
    _searching.searchBar.text = search;
    if (self.isViewLoaded) [self reload];
}
- (void)updateSearchResultsForSearchController:(UISearchController*)s {
    if ([s.searchBar.text ?: @"" isEqualToString:_search ?: @""]) return;
    _search = [s.searchBar.text copy];
    [self reload];
}

- (Row)rowFor:(const CodeRef&)ref {
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    const CodeState state = [desk stateOf:ref];
    NSString* about = ns_of([desk aboutCode:ref]);
    if (!state.changed) return {ref, TitleOf(ref), about, ref.kind == Kind::Program ? @"cpu" : @"curlybraces", VIaTheme.textSecondary};
    if (state.left_out.empty()) return {ref, TitleOf(ref), [NSString stringWithFormat:@"%@  ·  changed, used %@", about, [desk whenUsed:ref.kind]], @"checkmark.circle.fill", VIaTheme.ok};
    return {ref, TitleOf(ref), [@"Changed, not used: " stringByAppendingString:ns_of(state.left_out)], @"exclamationmark.triangle.fill", VIaTheme.warn};
}

- (void)reload {
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    const std::string part = std_of([_search stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet]);
    const auto rows = [&](Kind kind, const std::vector<std::string>& names) {
        std::vector<Row> out;
        for (const std::string& n : matching(names, part, kNamesShown)) out.push_back([self rowFor:{kind, n, 0}]);
        return out;
    };
    _sections.clear();
    const std::vector<Setting> set = desk.settings;
    if (part.empty()) {
        NSString* detail = set.empty() ? @"None set: the engine uses its own values" : [NSString stringWithFormat:@"%zu set", set.size()];
        _sections.push_back({@"Settings", nil, {{{Kind::Setting, "", 0}, @"Engine settings", detail, @"slider.horizontal.3", set.empty() ? VIaTheme.textSecondary : VIaTheme.ok}}});
        std::vector<Row> changed;
        for (const CodeRef& r : [desk changedCode]) changed.push_back([self rowFor:r]);
        if (!changed.empty()) _sections.push_back({@"Changed by you", nil, std::move(changed)});
    } else {
        std::vector<Row> found;
        for (const std::string& n : matching(desk.settingNames, part, kNamesShown)) {
            const auto s = std::find_if(set.begin(), set.end(), [&](const Setting& x) { return x.name == n; });
            const bool is_set = s != set.end();
            found.push_back({{Kind::Setting, n, 0}, ns_of(n), is_set ? [@"= " stringByAppendingString:ns_of(s->value)] : @"Not set. Tap to set it.", @"slider.horizontal.3",
                             is_set ? VIaTheme.ok : VIaTheme.textSecondary});
        }
        if (!found.empty()) _sections.push_back({@"Settings", nil, std::move(found)});
    }
    std::vector<Row> programs = rows(Kind::Program, desk.programNames);
    if (part.empty() || !programs.empty())
        _sections.push_back({@"The engine's GPU code", desk.programNames.empty() ? @"This build of the app has no engine, so there is none here." : nil, std::move(programs)});
    std::vector<Row> shaders = rows(Kind::Shader, desk.shaderNames);
    NSString* note = desk.shaderNote;
    if (shaders.size() == kNamesShown) note = [NSString stringWithFormat:@"%@. The first %zu are listed: search for the one you need.", note, kNamesShown];
    if (part.empty() || !shaders.empty()) _sections.push_back({@"The game's shaders", note, std::move(shaders)});
    _sections.push_back({nil, @"The compiled code of the app and the engine cannot be changed on an iPhone: iOS runs only what was signed. A mistake in it takes a new IPA.", {}});
    [self.tableView reloadData];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView*)t { return (NSInteger)_sections.size(); }
- (NSInteger)tableView:(UITableView*)t numberOfRowsInSection:(NSInteger)s { return (NSInteger)_sections[(size_t)s].rows.size(); }
- (NSString*)tableView:(UITableView*)t titleForHeaderInSection:(NSInteger)s { return _sections[(size_t)s].title; }
- (NSString*)tableView:(UITableView*)t titleForFooterInSection:(NSInteger)s { return _sections[(size_t)s].footer; }

- (UITableViewCell*)tableView:(UITableView*)t cellForRowAtIndexPath:(NSIndexPath*)at {
    const Row& r = _sections[(size_t)at.section].rows[(size_t)at.row];
    UITableViewCell* cell = [t dequeueReusableCellWithIdentifier:@"code"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"code"];
    UIListContentConfiguration* c = [UIListContentConfiguration subtitleCellConfiguration];
    c.text = r.title;
    c.textProperties.font = r.ref.kind == Kind::Setting && r.ref.name.empty() ? [VIaTheme font:15 weight:UIFontWeightSemibold] : [VIaTheme mono:14];
    c.textProperties.color = VIaTheme.textPrimary;
    c.textProperties.lineBreakMode = NSLineBreakByCharWrapping;
    c.secondaryText = r.detail;
    c.secondaryTextProperties.font = [VIaTheme font:12 weight:UIFontWeightRegular];
    c.secondaryTextProperties.color = VIaTheme.textSecondary;
    c.image = [UIImage systemImageNamed:r.symbol];
    c.imageProperties.tintColor = r.colour;
    c.imageProperties.reservedLayoutSize = CGSizeMake(24, 24);
    cell.contentConfiguration = c;
    UIBackgroundConfiguration* b = [UIBackgroundConfiguration listGroupedCellConfiguration];
    b.backgroundColor = VIaTheme.card;
    cell.backgroundConfiguration = b;
    cell.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
    return cell;
}

- (void)tableView:(UITableView*)t didSelectRowAtIndexPath:(NSIndexPath*)at {
    [t deselectRowAtIndexPath:at animated:YES];
    CodeRef ref = _sections[(size_t)at.section].rows[(size_t)at.row].ref;
    [self.navigationController pushViewController:[[VIaCodeEditorViewController alloc] initWithCode:ref] animated:YES];
}
@end

// ---- the editor

@implementation VIaCodeEditorViewController {
    CodeRef _ref;
    VIaCodeTextView* _editor;
    UITableView* _notes;
    NSLayoutConstraint* _notesHeight;
    UILabel* _state;
    UILabel* _place;
    UIBarButtonItem *_check, *_save;
    NSString* _stored;    // the text as it was read or saved last
    std::vector<size_t> _shownLines;
    BOOL _busy;
    BOOL _toFill;         // the line to open at is a setting that has no value yet
}

- (instancetype)initWithCode:(const CodeRef&)ref {
    if ((self = [super initWithNibName:nil bundle:nil])) _ref = ref;
    return self;
}
- (VIaCodeTextView*)editor { return _editor; }

- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = TitleOf(_ref);
    self.view.backgroundColor = VIaTheme.background;
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"chevron.backward"] style:UIBarButtonItemStylePlain target:self
                                                                            action:@selector(backTapped)];
    self.navigationItem.leftBarButtonItem.accessibilityLabel = @"Back";
    _check = [[UIBarButtonItem alloc] initWithTitle:@"Check" style:UIBarButtonItemStylePlain target:self action:@selector(checkTapped)];
    _save = [[UIBarButtonItem alloc] initWithTitle:@"Save" style:UIBarButtonItemStyleDone target:self action:@selector(saveTapped)];
    self.navigationItem.rightBarButtonItems = @[ [[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"ellipsis.circle"] menu:[self menu]], _save, _check ];
    self.navigationItem.rightBarButtonItems.firstObject.accessibilityLabel = @"More";

    _editor = [[VIaCodeTextView alloc] initWithLanguage:_ref.kind == Kind::Setting ? CodeLanguage::Settings : CodeLanguage::Metal];
    _notes = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStylePlain];
    _notes.dataSource = self;
    _notes.delegate = self;
    _notes.backgroundColor = VIaTheme.card;
    _notes.separatorColor = VIaTheme.stroke;
    _state = [UILabel new];
    _state.font = [VIaTheme font:12 weight:UIFontWeightSemibold];
    _state.numberOfLines = 2;
    _place = [UILabel new];
    _place.font = [VIaTheme mono:11];
    _place.textColor = VIaTheme.textSecondary;
    [_place setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [_place setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIStackView* bar = [[UIStackView alloc] initWithArrangedSubviews:@[ _state, _place ]];
    bar.spacing = 12;
    bar.alignment = UIStackViewAlignmentCenter;
    for (UIView* v in @[ _editor, _notes, bar ]) {
        v.translatesAutoresizingMaskIntoConstraints = NO;
        [self.view addSubview:v];
    }
    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    self.view.keyboardLayoutGuide.followsUndockedKeyboard = NO;
    _notesHeight = [_notes.heightAnchor constraintEqualToConstant:0];
    [NSLayoutConstraint activateConstraints:@[
        [_editor.topAnchor constraintEqualToAnchor:g.topAnchor],
        [_editor.leadingAnchor constraintEqualToAnchor:g.leadingAnchor],
        [_editor.trailingAnchor constraintEqualToAnchor:g.trailingAnchor],
        [_notes.topAnchor constraintEqualToAnchor:_editor.bottomAnchor],
        [_notes.leadingAnchor constraintEqualToAnchor:g.leadingAnchor],
        [_notes.trailingAnchor constraintEqualToAnchor:g.trailingAnchor],
        _notesHeight,
        [bar.topAnchor constraintEqualToAnchor:_notes.bottomAnchor constant:4],
        [bar.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:14],
        [bar.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-14],
        [bar.heightAnchor constraintGreaterThanOrEqualToConstant:24],
        [bar.bottomAnchor constraintEqualToAnchor:self.view.keyboardLayoutGuide.topAnchor constant:-4],
    ]];

    __weak VIaCodeEditorViewController* weak = self;
    _editor.onChange = ^(BOOL edited) { [weak changed:edited]; };
    [self load];
}

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    if (_ref.line) [_editor goToLine:_ref.line column:_toFill ? 1000 : 0];
    if (_toFill) [_editor.field becomeFirstResponder];
    _ref.line = 0;
    _toFill = NO;
}

- (void)load {
    std::string text, error;
    const BOOL ok = [VIaCodeDesk.shared readCurrent:_ref text:&text error:&error];
    NSString* s = [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
    if (!ok || !s) {
        [self say:ok ? @"This text is not UTF-8" : ns_of(error) colour:VIaTheme.bad];
        [VIaLog error:@"%@ cannot be read: %@", self.title, _state.text];
        _editor.field.editable = NO;
        _check.enabled = _save.enabled = NO;
        return;
    }
    if (_ref.kind == Kind::Setting && !_ref.name.empty()) {
        for (const Setting& x : parse_settings(text, {}).settings)
            if (x.name == _ref.name) _ref.line = x.line;
        if (!_ref.line) {  // it is not set: a new line to fill in
            text = with_setting(text, _ref.name, "");
            s = ns_of(text);
            _ref.line = static_cast<size_t>(std::count(text.begin(), text.end(), '\n'));
            _toFill = YES;
        }
    }
    _editor.text = s;
    _stored = [s copy];
    [self showStanding];
    [self changed:NO];
}

// ---- what is said about the text

- (void)say:(NSString*)text colour:(UIColor*)colour {
    _state.text = text;
    _state.textColor = colour;
}

- (BOOL)unsaved { return ![_editor.text isEqualToString:_stored]; }

- (void)showStanding {
    const CodeState state = [VIaCodeDesk.shared stateOf:_ref];
    NSString* when = [VIaCodeDesk.shared whenUsed:_ref.kind];
    if (_ref.kind == Kind::Setting) [self say:[@"The settings count " stringByAppendingString:when] colour:VIaTheme.textSecondary];
    else if (!state.changed) [self say:@"The original" colour:VIaTheme.textSecondary];
    else if (state.left_out.empty()) [self say:[@"Changed, used " stringByAppendingString:when] colour:VIaTheme.ok];
    else [self say:[@"Changed, not used: " stringByAppendingString:ns_of(state.left_out)] colour:VIaTheme.warn];
}

- (void)changed:(BOOL)edited {
    _place.text = [NSString stringWithFormat:@"line %zu of %zu, column %zu", _editor.line, _editor.lineCount, _editor.column];
    if (edited && !_busy) {
        if (self.unsaved) [self say:@"Not saved" colour:VIaTheme.warn];
        else [self showStanding];
    }
    std::vector<size_t> lines;
    for (const CodeNote& n : _editor.notes) lines.push_back(n.line);
    if (lines == _shownLines) return;
    _shownLines = std::move(lines);
    [self showNotes];
}

- (void)showNotes {
    [_notes reloadData];
    [_notes layoutIfNeeded];
    _notesHeight.constant = _editor.notes.empty() ? 0 : std::min<CGFloat>(_notes.contentSize.height, self.view.bounds.size.height * 0.28);
    [self.view layoutIfNeeded];
}

- (void)checkThen:(void (^)(const CodeCheck&))next {
    if (_busy) return;
    _busy = YES;
    _check.enabled = _save.enabled = NO;
    NSString* text = [_editor.text copy];
    [self say:_ref.kind == Kind::Setting ? @"Checking..." : @"The Metal compiler is reading it..." colour:VIaTheme.textSecondary];
    [VIaCodeDesk.shared check:_ref text:std_of(text) done:^(const CodeCheck& c) {
        self->_busy = NO;
        self->_check.enabled = self->_save.enabled = YES;
        if (![text isEqualToString:self->_editor.text]) return [self say:@"The text was changed meanwhile: check it again" colour:VIaTheme.warn];
        [self took:c];
        next(c);
    }];
}

- (void)took:(const CodeCheck&)c {
    [_editor setNotes:c.notes];
    _shownLines.clear();
    for (const CodeNote& n : c.notes) _shownLines.push_back(n.line);
    [self showNotes];
    const auto errors = std::count_if(c.notes.begin(), c.notes.end(), [](const CodeNote& n) { return n.error; });
    if (!c.problem.empty()) [self say:ns_of(c.problem) colour:VIaTheme.bad];
    else if (!c.ok) [self say:[NSString stringWithFormat:@"%ld error%@", (long)errors, errors == 1 ? @"" : @"s"] colour:VIaTheme.bad];
    else if (_ref.kind == Kind::Setting) [self say:@"The engine takes these settings" colour:VIaTheme.ok];
    else [self say:[NSString stringWithFormat:@"Compiles on this device (%.0f ms)", c.millis] colour:VIaTheme.ok];
    [VIaCodeDesk.shared logCheck:c of:_ref];
    if (errors)
        for (const CodeNote& n : c.notes)
            if (n.error) return [_editor goToLine:n.line column:n.column];
}

// ---- buttons

- (void)checkTapped { [self checkThen:^(const CodeCheck&) {}]; }

- (void)saveTapped {
    [self checkThen:^(const CodeCheck& c) { [self store:c]; }];
}

- (void)store:(const CodeCheck&)c {
    std::string error;
    NSString* text = _editor.text;
    if (![VIaCodeDesk.shared save:_ref text:std_of(text) compiles:c.ok error:&error]) {
        [VIaLog error:@"%@ was not saved: %@", self.title, ns_of(error)];
        return [self say:[@"Not saved: " stringByAppendingString:ns_of(error)] colour:VIaTheme.bad];
    }
    _stored = [text copy];
    if (_ref.kind == Kind::Setting && !c.ok) [self say:@"Saved. The lines with an error are left out." colour:VIaTheme.warn];
    else if (c.ok) [self say:[NSString stringWithFormat:@"Saved, used %@", [VIaCodeDesk.shared whenUsed:_ref.kind]] colour:VIaTheme.ok];
    else [self say:[NSString stringWithFormat:@"%@. Saved as a draft: the engine keeps the original.", _state.text] colour:VIaTheme.warn];
    [VIaLog add:@"%@: %@", self.title, _state.text];
    [self useNow:c.ok];
}

// A shader goes to the running game at once. After a draft, or back at the original, that is the original's text.
- (void)useNow:(BOOL)changed {
    if (_ref.kind != Kind::Shader || !VIaCodeDesk.shared.running) return;
    NSString* title = self.title;
    [VIaCodeDesk.shared useShadersNow:^(NSString* said, BOOL ok) {
        if (ok) [VIaLog add:@"%@: %@", title, said];
        else [VIaLog error:@"%@: %@", title, said];
        if (!self.unsaved && (changed || !ok)) [self say:said colour:ok ? VIaTheme.ok : VIaTheme.bad];
    }];
}

- (void)backTapped {
    if (!self.unsaved) return [self leave];
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Save the changes?" message:nil preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Save" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self checkThen:^(const CodeCheck& c) {
            [self store:c];
            if (!self.unsaved && c.ok) [self leave];
        }];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Discard" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) { [self leave]; }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Keep editing" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}
- (void)leave { [self.navigationController popViewControllerAnimated:YES]; }

- (UIMenu*)menu {
    __weak VIaCodeEditorViewController* weak = self;
    const auto item = [](NSString* title, NSString* symbol, void (^act)(void)) {
        return [UIAction actionWithTitle:title image:[UIImage systemImageNamed:symbol] identifier:nil handler:^(UIAction*) { act(); }];
    };
    UIAction* restore = item(@"Back to the original", @"arrow.counterclockwise", ^{ [weak restoreTapped]; });
    restore.attributes = UIMenuElementAttributesDestructive;
    return [UIMenu menuWithChildren:@[
        item(@"Find", @"magnifyingglass", ^{ [weak.editor.field.findInteraction presentFindNavigatorShowingReplace:NO]; }),
        item(@"Find and replace", @"arrow.left.arrow.right", ^{ [weak.editor.field.findInteraction presentFindNavigatorShowingReplace:YES]; }),
        item(@"Go to line", @"arrow.turn.down.right", ^{ [weak goToLineTapped]; }),
        item(@"Copy all", @"doc.on.doc", ^{ UIPasteboard.generalPasteboard.string = weak.editor.text; }),
        item(@"Replace all with the copied text", @"doc.on.clipboard", ^{ [weak pasteAll]; }),
        restore,
    ]];
}

- (void)pasteAll {
    NSString* text = UIPasteboard.generalPasteboard.string;
    if (text.length) [_editor replaceText:[text stringByReplacingOccurrencesOfString:@"\r\n" withString:@"\n"]];
    else [self say:@"Nothing is copied" colour:VIaTheme.warn];
}

- (void)goToLineTapped {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Go to line" message:nil preferredStyle:UIAlertControllerStyleAlert];
    [a addTextFieldWithConfigurationHandler:^(UITextField* f) { f.keyboardType = UIKeyboardTypeNumberPad; }];
    __weak UIAlertController* weak = a;
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Go" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        const NSInteger line = weak.textFields.firstObject.text.integerValue;
        if (line > 0) [self->_editor goToLine:(size_t)line column:0];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)restoreTapped {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Back to the original?" message:@"Your version of this text is deleted." preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Delete my version" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        std::string error;
        if (![VIaCodeDesk.shared takeBack:self->_ref error:&error]) [VIaLog error:@"%@: %@", self.title, ns_of(error)];
        self->_ref.line = 0;
        if (self->_ref.kind == Kind::Setting) self->_ref.name.clear();
        [self load];
        [self useNow:NO];
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

// ---- the compiler's notes

- (NSInteger)tableView:(UITableView*)t numberOfRowsInSection:(NSInteger)s { return (NSInteger)_editor.notes.size(); }
- (UITableViewCell*)tableView:(UITableView*)t cellForRowAtIndexPath:(NSIndexPath*)at {
    const CodeNote& n = _editor.notes[(size_t)at.row];
    UITableViewCell* cell = [t dequeueReusableCellWithIdentifier:@"note"] ?: [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"note"];
    UIListContentConfiguration* c = [UIListContentConfiguration cellConfiguration];
    c.text = [NSString stringWithFormat:@"Line %zu: %@", n.line, ns_of(n.text)];
    c.textProperties.font = [VIaTheme mono:12];
    c.textProperties.color = VIaTheme.textPrimary;
    c.image = [UIImage systemImageNamed:n.error ? @"xmark.octagon.fill" : @"exclamationmark.triangle.fill"];
    c.imageProperties.tintColor = n.error ? VIaTheme.bad : VIaTheme.warn;
    c.imageProperties.maximumSize = CGSizeMake(16, 16);
    c.imageToTextPadding = 8;
    c.directionalLayoutMargins = NSDirectionalEdgeInsetsMake(7, 12, 7, 12);
    cell.contentConfiguration = c;
    cell.backgroundColor = VIaTheme.card;
    return cell;
}
- (void)tableView:(UITableView*)t didSelectRowAtIndexPath:(NSIndexPath*)at {
    [t deselectRowAtIndexPath:at animated:YES];
    const CodeNote n = _editor.notes[(size_t)at.row];
    [_editor goToLine:n.line column:n.column];
    [_editor.field becomeFirstResponder];
}
@end
