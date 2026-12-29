#import "CodeTextView.h"

#include <algorithm>
#include <map>

#import "Theme.h"

using namespace via::app;

static const CGFloat kTop = 8;
static const size_t kLinesBeyond = 60;  // coloured above and below what is on the screen

@interface VIaCodeGutter : UIView
@property(nonatomic, weak) VIaCodeTextView* owner;
@end

@interface VIaCodeTextView () <UITextViewDelegate>
- (void)drawNumbersInGutter:(UIView*)gutter;
@end

@implementation VIaCodeGutter
- (void)drawRect:(CGRect)rect { [self.owner drawNumbersInGutter:self]; }
@end

@implementation VIaCodeTextView {
    CodeLanguage _language;
    UITextView* _field;
    VIaCodeGutter* _gutter;
    NSLayoutConstraint* _gutterWidth;
    std::u16string _characters;  // the field's text
    LineIndex _index;
    std::vector<CodeNote> _notes;
    NSRange _coloured;
    size_t _editLine;  // where the edit that is coming begins; 0: not known
    BOOL _inserting;
}

- (instancetype)initWithLanguage:(CodeLanguage)language {
    if (!(self = [super initWithFrame:CGRectZero])) return nil;
    _language = language;
    self.backgroundColor = [VIaTheme hex:0x05070C alpha:1];

    _field = [UITextView textViewUsingTextLayoutManager:NO];  // TextKit 1: it says where each line stands
    _field.layoutManager.allowsNonContiguousLayout = NO;      // else the text's height, and the place scrolled to, change with each part laid out
    _field.backgroundColor = UIColor.clearColor;
    _field.font = [VIaTheme mono:13];
    _field.textColor = VIaTheme.textPrimary;
    _field.tintColor = VIaTheme.accentB;
    _field.textContainerInset = UIEdgeInsetsMake(kTop, 2, 120, 8);
    _field.indicatorStyle = UIScrollViewIndicatorStyleWhite;
    _field.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
    _field.alwaysBounceVertical = YES;
    _field.keyboardDismissMode = UIScrollViewKeyboardDismissModeInteractive;
    _field.keyboardType = UIKeyboardTypeASCIICapable;
    _field.keyboardAppearance = UIKeyboardAppearanceDark;
    _field.autocorrectionType = UITextAutocorrectionTypeNo;
    _field.autocapitalizationType = UITextAutocapitalizationTypeNone;
    _field.spellCheckingType = UITextSpellCheckingTypeNo;
    _field.smartQuotesType = UITextSmartQuotesTypeNo;
    _field.smartDashesType = UITextSmartDashesTypeNo;
    _field.smartInsertDeleteType = UITextSmartInsertDeleteTypeNo;
    _field.inlinePredictionType = UITextInlinePredictionTypeNo;
    _field.writingToolsBehavior = UIWritingToolsBehaviorNone;
    _field.semanticContentAttribute = UISemanticContentAttributeForceLeftToRight;
    _field.textAlignment = NSTextAlignmentLeft;
    _field.findInteractionEnabled = YES;
    _field.accessibilityIdentifier = @"code-text";
    _field.inputAccessoryView = [self keyRow];
    _field.delegate = self;

    _gutter = [VIaCodeGutter new];
    _gutter.owner = self;
    _gutter.backgroundColor = [VIaTheme hex:0x0D111B alpha:1];
    _gutter.contentMode = UIViewContentModeRedraw;
    _gutter.isAccessibilityElement = NO;
    for (UIView* v in @[ _field, _gutter ]) {
        v.translatesAutoresizingMaskIntoConstraints = NO;
        [self addSubview:v];
    }
    _gutterWidth = [_gutter.widthAnchor constraintEqualToConstant:36];
    [NSLayoutConstraint activateConstraints:@[
        [_gutter.leadingAnchor constraintEqualToAnchor:self.leadingAnchor],
        [_gutter.topAnchor constraintEqualToAnchor:self.topAnchor],
        [_gutter.bottomAnchor constraintEqualToAnchor:self.bottomAnchor],
        _gutterWidth,
        [_field.leadingAnchor constraintEqualToAnchor:_gutter.trailingAnchor],
        [_field.trailingAnchor constraintEqualToAnchor:self.trailingAnchor],
        [_field.topAnchor constraintEqualToAnchor:self.topAnchor],
        [_field.bottomAnchor constraintEqualToAnchor:self.bottomAnchor],
    ]];
    return self;
}

- (UITextView*)field { return _field; }

// ---- the text

static NSDictionary<NSAttributedStringKey, id>* PlainStyle() {
    static NSDictionary* style;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSMutableParagraphStyle* p = [NSMutableParagraphStyle new];
        p.lineBreakMode = NSLineBreakByCharWrapping;
        p.lineSpacing = 2;
        p.baseWritingDirection = NSWritingDirectionLeftToRight;
        style = @{NSFontAttributeName : [VIaTheme mono:13], NSForegroundColorAttributeName : VIaTheme.textPrimary, NSParagraphStyleAttributeName : p};
    });
    return style;
}

- (NSString*)text { return _field.text; }
- (void)setText:(NSString*)text {
    _field.attributedText = [[NSAttributedString alloc] initWithString:text attributes:PlainStyle()];
    _field.typingAttributes = PlainStyle();
    _field.selectedRange = NSMakeRange(0, 0);
    [_field.undoManager removeAllActions];
    _notes.clear();
    [self textChanged];
}

- (void)replaceText:(NSString*)text {
    _notes.clear();
    UITextRange* all = [_field textRangeFromPosition:_field.beginningOfDocument toPosition:_field.endOfDocument];
    [_field replaceRange:all withText:text];
    [self textViewDidChange:_field];
    [self goToLine:1 column:0];
}

- (void)textChanged {
    NSString* s = _field.textStorage.string;
    const size_t before = _index.count(), from = _editLine ? _editLine : self.line;
    _characters.resize(s.length);
    if (s.length) [s getCharacters:reinterpret_cast<unichar*>(_characters.data()) range:NSMakeRange(0, s.length)];
    _index.build(_characters);
    _editLine = 0;
    if (const size_t now = _index.count(); now != before)
        for (CodeNote& n : _notes)
            if (n.line > from) n.line = std::clamp<size_t>(n.line + now - before, 1, now);
    const size_t digits = std::max<size_t>(std::to_string(_index.count()).size(), 2);
    _gutterWidth.constant = std::ceil(digits * [@"0" sizeWithAttributes:@{NSFontAttributeName : [VIaTheme mono:11]}].width) + 16;
    _coloured = NSMakeRange(0, 0);
    [_gutter setNeedsDisplay];
}

- (size_t)line { return _index.line_at(std::min<size_t>(_field.selectedRange.location, _characters.size())); }
- (size_t)column { return std::min<size_t>(_field.selectedRange.location, _characters.size()) - _index.start_of(self.line) + 1; }
- (size_t)lineCount { return _index.count(); }

- (void)putCursorAtLine:(size_t)line column:(size_t)column {
    _field.selectedRange = NSMakeRange(std::min(_index.start_of(line) + (column ? column - 1 : 0), _index.end_of(line)), 0);
}
- (void)showCursor { [self showCharacter:_field.selectedRange.location tries:4]; }
- (void)goToLine:(size_t)line column:(size_t)column {
    [self putCursorAtLine:line column:column];
    [self showCursor];
}

- (CGRect)placeOf:(size_t)at {  // of the line with that character, in the field's text
    const size_t size = _characters.size();
    if (at > size || !size) return CGRectZero;
    NSLayoutManager* lm = _field.layoutManager;
    [lm ensureLayoutForTextContainer:_field.textContainer];
    if (at == size && lm.extraLineFragmentTextContainer) return lm.extraLineFragmentRect;
    return [lm lineFragmentRectForGlyphAtIndex:[lm glyphIndexForCharacterAtIndex:std::min(at, size - 1)] effectiveRange:nil];
}

- (BOOL)shows:(CGRect)place {
    const CGFloat y = CGRectGetMinY(place) + kTop - _field.contentOffset.y;
    return place.size.height > 0 && y >= 0 && y + place.size.height <= _field.bounds.size.height;
}
- (BOOL)showsLine:(size_t)line { return [self shows:[self placeOf:_index.start_of(line)]]; }

// The line of that character a third down the field, so that what stands above it is there to read. The field measures its text anew when
// its own height or the colours change and may lose the place by that, so it is looked at again in the next turns.
- (void)showCharacter:(size_t)at tries:(int)tries {
    [self layoutIfNeeded];
    const CGRect place = [self placeOf:at];
    if (CGRectIsEmpty(place)) return;
    if (![self shows:place] || tries == 4) {
        const CGFloat height = CGRectGetMaxY(place) + _field.textContainerInset.top + _field.textContainerInset.bottom;
        if (_field.contentSize.height < height) _field.contentSize = CGSizeMake(_field.contentSize.width, height);
        const CGFloat last = std::max<CGFloat>(0, _field.contentSize.height - _field.bounds.size.height);
        [_field setContentOffset:CGPointMake(0, std::clamp<CGFloat>(CGRectGetMinY(place) + kTop - _field.bounds.size.height / 3, 0, last)) animated:NO];
        [self colour];
        [_gutter setNeedsDisplay];
    }
    __weak VIaCodeTextView* weak = self;
    if (tries > 1)
        dispatch_async(dispatch_get_main_queue(), ^{
            if (weak && weak.field.selectedRange.location == at) [weak showCharacter:at tries:tries - 1];
        });
}

// ---- colours and marks

- (void)setNotes:(const std::vector<CodeNote>&)notes {
    _notes = notes;
    _coloured = NSMakeRange(0, 0);
    [self colour];
    [_gutter setNeedsDisplay];
}
- (const std::vector<CodeNote>&)notes { return _notes; }

- (NSRange)visibleGlyphs {
    const CGRect seen = CGRectMake(0, _field.contentOffset.y - kTop, _field.textContainer.size.width, _field.bounds.size.height);
    return [_field.layoutManager glyphRangeForBoundingRect:seen inTextContainer:_field.textContainer];
}

- (void)colour {
    if (_characters.empty() || _field.markedTextRange || !self.window) return;
    const NSRange seen = [_field.layoutManager characterRangeForGlyphRange:[self visibleGlyphs] actualGlyphRange:nil];
    if (_coloured.length && seen.location >= _coloured.location && NSMaxRange(seen) <= NSMaxRange(_coloured)) return;
    const size_t first = _index.line_at(seen.location), last = _index.line_at(NSMaxRange(seen));
    const size_t from = _index.start_of(first > kLinesBeyond ? first - kLinesBeyond : 1), to = _index.end_of(last + kLinesBeyond);
    static NSArray<UIColor*>* colours;  // in the order of CodeColor
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        colours = @[ [VIaTheme hex:0x7F8C98 alpha:1], [VIaTheme hex:0xFF7AB2 alpha:1], [VIaTheme hex:0x6BDFFF alpha:1], [VIaTheme hex:0xD9C97C alpha:1],
                     [VIaTheme hex:0xFF8170 alpha:1], [VIaTheme hex:0xFFA14F alpha:1], [VIaTheme hex:0x6BDFFF alpha:1] ];
    });
    NSTextStorage* s = _field.textStorage;
    const NSRange all = NSMakeRange(from, to - from);
    [s beginEditing];
    [s addAttribute:NSForegroundColorAttributeName value:VIaTheme.textPrimary range:all];
    [s removeAttribute:NSBackgroundColorAttributeName range:all];
    for (const ColorSpan& c : color_spans(_characters, from, to, _language))
        [s addAttribute:NSForegroundColorAttributeName value:colours[static_cast<NSUInteger>(c.color)]
                  range:NSMakeRange(c.at, std::min(c.size, _characters.size() - c.at))];
    for (const auto& [line, error] : [self marks]) {
        const size_t a = _index.start_of(line), b = _index.end_of(line);
        if (a >= from && b <= to) [s addAttribute:NSBackgroundColorAttributeName value:[(error ? VIaTheme.bad : VIaTheme.warn) colorWithAlphaComponent:0.28] range:NSMakeRange(a, b - a)];
    }
    [s endEditing];
    _coloured = all;
}

- (std::map<size_t, bool>)marks {  // line, and whether it has an error
    std::map<size_t, bool> out;
    for (const CodeNote& n : _notes)
        if (n.line >= 1 && n.line <= _index.count()) out[n.line] = out[n.line] || n.error;
    return out;
}

- (void)drawNumbersInGutter:(UIView*)gutter {
    const std::map<size_t, bool> marks = [self marks];
    const size_t cursor = self.line;
    NSLayoutManager* lm = _field.layoutManager;
    const CGFloat shift = kTop - _field.contentOffset.y, width = gutter.bounds.size.width;
    UIFont* font = [VIaTheme mono:11];
    const auto draw = [&](size_t line, CGRect fragment) {
        const auto mark = marks.find(line);
        UIColor* colour = line == cursor ? VIaTheme.textPrimary : [UIColor colorWithWhite:1 alpha:0.38];
        if (mark != marks.end()) {
            [(mark->second ? VIaTheme.bad : VIaTheme.warn) setFill];
            UIRectFill(CGRectMake(0, CGRectGetMinY(fragment) + shift, width, 17));
            colour = UIColor.blackColor;
        }
        NSString* n = [NSString stringWithFormat:@"%zu", line];
        NSDictionary* style = @{NSFontAttributeName : font, NSForegroundColorAttributeName : colour};
        [n drawAtPoint:CGPointMake(width - [n sizeWithAttributes:style].width - 6, CGRectGetMinY(fragment) + shift + 1.5) withAttributes:style];
    };
    [lm enumerateLineFragmentsForGlyphRange:[self visibleGlyphs] usingBlock:^(CGRect rect, CGRect, NSTextContainer*, NSRange glyphs, BOOL*) {
        const size_t at = [lm characterIndexForGlyphAtIndex:glyphs.location], line = self->_index.line_at(at);
        if (self->_index.start_of(line) == at) draw(line, rect);  // not where a long line goes on
    }];
    if (lm.extraLineFragmentTextContainer) draw(_index.count(), lm.extraLineFragmentRect);
}

- (void)layoutSubviews {
    [super layoutSubviews];
    [_gutter setNeedsDisplay];
    [self colour];
}
- (void)didMoveToWindow {
    [super didMoveToWindow];
    [self colour];
}

// ---- typing

- (void)scrollViewDidScroll:(UIScrollView*)s {
    [_gutter setNeedsDisplay];
    [self colour];
}

- (BOOL)textView:(UITextView*)view shouldChangeTextInRange:(NSRange)range replacementText:(NSString*)text {
    _editLine = _index.line_at(range.location);
    if (_inserting || ![text isEqualToString:@"\n"]) return YES;
    const std::u16string indent = indent_at(_characters, range.location, _language);
    if (indent.empty()) return YES;
    _inserting = YES;
    [_field insertText:[@"\n" stringByAppendingString:[NSString stringWithCharacters:reinterpret_cast<const unichar*>(indent.data()) length:indent.size()]]];
    _inserting = NO;
    return NO;
}

- (void)textViewDidChange:(UITextView*)view {
    [self textChanged];
    [self colour];
    if (self.onChange) self.onChange(YES);
}

- (void)textViewDidChangeSelection:(UITextView*)view {
    [_gutter setNeedsDisplay];
    if (self.onChange) self.onChange(NO);
}

- (UIView*)keyRow {
    UIInputView* row = [[UIInputView alloc] initWithFrame:CGRectMake(0, 0, 320, 46) inputViewStyle:UIInputViewStyleKeyboard];
    row.allowsSelfSizing = NO;
    UIStackView* keys = [UIStackView new];
    keys.spacing = 6;
    __weak VIaCodeTextView* weak = self;
    const auto key = [](NSString* title, NSString* symbol, NSString* label, void (^tap)(void)) {
        UIButton* b = [UIButton buttonWithType:UIButtonTypeSystem];
        if (symbol) [b setImage:[UIImage systemImageNamed:symbol] forState:UIControlStateNormal];
        else [b setTitle:title forState:UIControlStateNormal];
        b.titleLabel.font = [UIFont monospacedSystemFontOfSize:17 weight:UIFontWeightMedium];
        b.tintColor = VIaTheme.textPrimary;
        b.backgroundColor = [UIColor colorWithWhite:1 alpha:0.14];
        b.layer.cornerRadius = 6;
        b.accessibilityLabel = label;
        [b.widthAnchor constraintGreaterThanOrEqualToConstant:34].active = YES;
        [b addAction:[UIAction actionWithHandler:^(UIAction*) { tap(); }] forControlEvents:UIControlEventTouchUpInside];
        return b;
    };
    [keys addArrangedSubview:key(nil, @"arrow.right.to.line", @"Indent", ^{ [weak.field insertText:@"    "]; })];
    NSString* characters = _language == CodeLanguage::Python ? @"( ) [ ] : = . , _ ' \" + - * / % < > ! { } # | & 0 1" : @"; ( ) { } [ ] = . , _ + - * / < > & | ! : \" # 0 1";
    for (NSString* c in [characters componentsSeparatedByString:@" "])
        [keys addArrangedSubview:key(c, nil, c, ^{ [weak.field insertText:c]; })];
    UIScrollView* scroll = [UIScrollView new];
    scroll.showsHorizontalScrollIndicator = NO;
    keys.translatesAutoresizingMaskIntoConstraints = NO;
    [scroll addSubview:keys];
    UIStackView* fixed = [[UIStackView alloc] initWithArrangedSubviews:@[
        key(nil, @"arrow.uturn.backward", @"Undo", ^{ [weak.field.undoManager undo]; }), key(nil, @"arrow.uturn.forward", @"Redo", ^{ [weak.field.undoManager redo]; }),
        scroll, key(nil, @"keyboard.chevron.compact.down", @"Hide the keyboard", ^{ [weak.field resignFirstResponder]; })
    ]];
    fixed.spacing = 6;
    fixed.translatesAutoresizingMaskIntoConstraints = NO;
    [row addSubview:fixed];
    UILayoutGuide* g = row.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [fixed.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:6],
        [fixed.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-6],
        [fixed.topAnchor constraintEqualToAnchor:row.topAnchor constant:5],
        [fixed.heightAnchor constraintEqualToConstant:36],
        [keys.leadingAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.leadingAnchor],
        [keys.trailingAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.trailingAnchor],
        [keys.topAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.topAnchor],
        [keys.bottomAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.bottomAnchor],
        [keys.heightAnchor constraintEqualToAnchor:scroll.heightAnchor],
    ]];
    return row;
}
@end
