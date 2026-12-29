#pragma once

// The field of the code editor: a text with line numbers beside it, coloured as code (CodeText.h), with marked lines and, above the
// keyboard, a row of the characters code needs.

#import <UIKit/UIKit.h>

#include "CodeEdits.h"
#include "CodeText.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaCodeTextView : UIView
- (instancetype)initWithLanguage:(via::app::CodeLanguage)language;
@property(nonatomic, readonly) UITextView* field;
@property(nonatomic, copy) NSString* text;                   // setting it forgets what can be undone
- (void)replaceText:(NSString*)text;                         // as one step that can be undone
@property(nonatomic, copy, nullable) void (^onChange)(BOOL edited);  // the text was edited, or only the cursor moved

@property(nonatomic, readonly) size_t line, column, lineCount;  // of the cursor, from 1
- (void)goToLine:(size_t)line column:(size_t)column;            // column 0: the line's start
- (void)putCursorAtLine:(size_t)line column:(size_t)column;     // the same without scrolling: the field is not on the screen yet
- (void)showCursor;
- (BOOL)showsLine:(size_t)line;                                 // it is on the screen

// The lines to mark. They follow their text while lines are added and taken out above them.
- (void)setNotes:(const std::vector<via::app::CodeNote>&)notes;
- (const std::vector<via::app::CodeNote>&)notes;
@end

NS_ASSUME_NONNULL_END
