// Compiled into a separate test binary. No live input sources are changed.
#define OC_TESTING 1
#import "../macos/OpenCorrect.mm"
#include <cassert>

// Use a real AppKit text storage and replacement implementation. Only
// the range query needs adapting from NSTextInputClient to IMKTextInput.
@interface TextDocument : NSTextView
@end
@implementation TextDocument
- (NSAttributedString *)attributedSubstringFromRange:(NSRange)range {
    return [self attributedSubstringForProposedRange:range actualRange:nullptr];
}
- (NSInteger)length { return (NSInteger)self.string.length; }
@end

@interface Probe : NSObject
@property(copy) NSString *text;
@property NSRange selection;
@property BOOL marked;
@property BOOL reject;
@property(copy) NSString *bundleIdentifier;
@end
@implementation Probe
- (NSRange)selectedRange { return _selection; }
- (NSRange)markedRange { return _marked ? NSMakeRange(0,1) : NSMakeRange(NSNotFound,NSNotFound); }
- (BOOL)hasMarkedText { return _marked; }
- (NSAttributedString *)attributedSubstringFromRange:(NSRange)range {
    if (NSMaxRange(range) > _text.length) return nil;
    return [[NSAttributedString alloc] initWithString:[_text substringWithRange:range]];
}
- (void)insertText:(NSString *)s replacementRange:(NSRange)r {
    if (_reject) return;
    if (r.location == NSNotFound) r = _selection;
    self.text = [_text stringByReplacingCharactersInRange:r withString:s];
    _selection = NSMakeRange(r.location+s.length, 0);
}
@end

int main(int argc, char **argv) {
    @autoreleasepool {
        assert(argc == 2 && engine.Load(Utf8ToWide(argv[1]), L"it_IT"));
        NSString *suite = [@"OpenCorrect.tests." stringByAppendingString:NSUUID.UUID.UUIDString];
        prefs = [[NSUserDefaults alloc] initWithSuiteName:suite];
        configure();
        assert([prefs boolForKey:@"Personal"]);
        [NSApplication sharedApplication];
        settings = [OCPreferences new];
        OCBar *bar = [OCBar new];
        assert(bar.choices.count == 3);
        for (NSInteger i=0; i<3; ++i)
            assert(!bar.choices[i].bordered && bar.choices[i].tag == i);
        [bar present:YES];
        [settings setBarVisible:NO];
        assert(!bar.showing && ![prefs boolForKey:@"Bar"] && [prefs boolForKey:@"Enabled"]);
        [settings setBarVisible:YES];
        assert([prefs boolForKey:@"Bar"]);
        TextDocument *doc = [[TextDocument alloc] initWithFrame:NSMakeRect(0,0,500,180)];
        doc.automaticSpellingCorrectionEnabled = NO;
        doc.automaticTextReplacementEnabled = NO;
        doc.string = @"👋 voglio ";
        doc.selectedRange = NSMakeRange(doc.string.length,0);
        OCEditor *native = [OCEditor new];
        for (auto c : std::wstring(L"anch ")) assert([native type:c client:doc]);
        assert([doc.string isEqual:@"👋 voglio anche "]);
        assert([native type:'.' client:doc] && [doc.string isEqual:@"👋 voglio anche."]);
        doc.selectedRange = NSMakeRange(5,0);
        assert(![native type:' ' client:doc]);
        puts("PASS: real NSTextView, completion, punctuation and mid-word guard");
        for (NSString *sample in @[@"ciao come stai io stao bene brotehr tu", @"che cringe bro", @"mi ha ghostato", @"ti faccio uno squillo", @"un caro saluto", @"le confermo la prenotazione"]) {
            doc.string = @"";
            doc.selectedRange = NSMakeRange(0,0);
            native = [OCEditor new];
            for (auto c : units(sample)) assert([native type:c client:doc]);
            NSString *expected = [sample hasPrefix:@"ciao come"] ? @"ciao come stai io sto bene brother tu" : sample;
            if (![doc.string.lowercaseString isEqual:expected]) { NSLog(@"Mismatch %@ -> %@",sample,doc.string); return 5; }
        }
        puts("PASS: six full AppKit typing samples");
        Probe *p = [Probe new];
        p.text = @"👋 voglio ";
        p.selection = NSMakeRange(p.text.length, 0);
        OCEditor *editor = [OCEditor new];
        for (auto c : std::wstring(L"anch ")) assert([editor type:c client:p]);
        assert([p.text isEqual:@"👋 voglio anche "]);
        assert([editor type:27 client:p] && [p.text isEqual:@"👋 voglio anch"]);
        assert([prefs objectForKey:@"Profile"]); // Personal is on by default, so an Esc undo is kept.
        p.text = @"👋 Ho visto il i";
        p.selection = NSMakeRange(p.text.length,0);
        assert([editor type:'l' client:p] && [editor choose:1 client:p]);
        assert([p.text isEqual:@"👋 Ho visto il "]);
        assert([editor type:27 client:p] && [p.text isEqual:@"👋 Ho visto il il"]);
        // Backspace right after a correction restores the typed word without the space, like Esc.
        Probe *b = [Probe new];
        b.text = @"";
        b.selection = NSMakeRange(0,0);
        OCEditor *backspace = [OCEditor new];
        for (auto c : std::wstring(L"Ciao come stai io stao")) assert([backspace type:c client:b]);
        assert([backspace type:' ' client:b] && [b.text isEqual:@"Ciao come stai io sto "]);
        assert([backspace type:127 client:b] && [b.text isEqual:@"Ciao come stai io stao"]);
        assert(![backspace type:127 client:b]); // a second Backspace is an ordinary deletion
        Probe *d = [Probe new];
        d.text = @"";
        d.selection = NSMakeRange(0,0);
        OCEditor *typed = [OCEditor new];
        for (auto c : std::wstring(L"Ciao come stai io stao")) assert([typed type:c client:d]);
        assert([typed type:' ' client:d] && [typed type:'x' client:d]);
        assert(![typed type:127 client:d]); // typing again ends the Backspace undo
        profile = {}; // the Esc above remembered the anch reversal, so the completion starts from a clean profile

        Probe *k = [Probe new];
        k.text = @"👋 voglio ";
        k.selection = NSMakeRange(k.text.length, 0);
        OCEditor *completion = [OCEditor new];
        for (auto c : std::wstring(L"anch ")) assert([completion type:c client:k]);
        // Backspace right after a completion restores the typed word, and that reversal is remembered.
        assert([k.text isEqual:@"👋 voglio anche "] && [completion type:127 client:k] && [k.text isEqual:@"👋 voglio anch"]);
        k.text = @"👋 voglio ";
        k.selection = NSMakeRange(k.text.length, 0);
        OCEditor *again = [OCEditor new];
        for (auto c : std::wstring(L"anch ")) assert([again type:c client:k]);
        assert([k.text isEqual:@"👋 voglio anch "]); // not completed again
        Probe *n = [Probe new];
        n.text = @"Buona";
        n.selection = NSMakeRange(5,0);
        assert(![[OCEditor new] type:127 client:n]);
        p.text = @"Ho un amic";
        p.selection = NSMakeRange(p.text.length,0);
        assert([editor type:'a' client:p]);
        p.text = @"Ho un amico";
        assert(![editor choose:1 client:p] && [p.text isEqual:@"Ho un amico"]);
        p.text = @"Buona";
        p.selection = NSMakeRange(5, 0);
        assert([editor type:' ' client:p]);
        p.selection = NSMakeRange(1, 0);
        assert(![editor choose:1 client:p] && [p.text isEqual:@"Buona "]);
        p.selection = NSMakeRange(0, 3);
        assert(![editor type:'a' client:p]);
        p.marked = YES;
        p.selection = NSMakeRange(p.text.length, 0);
        assert(![editor type:'a' client:p]);
        p.marked = NO;
        [prefs setBool:YES forKey:@"Personal"];
        p.text = @"Buona";
        p.selection = NSMakeRange(5,0);
        assert([editor type:' ' client:p]);
        p.reject = YES;
        [editor choose:0 client:p];
        assert([prefs objectForKey:@"Profile"] && [p.text isEqual:@"Buona "]); // one Esc is enough to remember the reversal
        p.reject = NO;
        for (int i=0; i<2; ++i) {
            p.text = @"Buona";
            p.selection = NSMakeRange(5,0);
            assert([editor type:' ' client:p] && [editor choose:0 client:p]);
            assert([p.text isEqual:@"Buona serata "]);
        }
        assert([prefs dataForKey:@"Profile"].length == 2048);
        profile = {};
        configure();
        assert(profile.Count(TypingMemory::Key(TypingMemory::Kind::Choice,L"buona",L"serata")) == 2);
        [prefs setBool:NO forKey:@"Personal"];
        configure();
        assert(!profile.entries.back());
        [prefs setBool:YES forKey:@"Personal"];
        resetMemory();
        configure();
        assert(!profile.entries.back() && ![prefs objectForKey:@"Profile"]);
        [prefs setBool:NO forKey:@"Personal"];
        assert(![prefs boolForKey:@"WritingStats"] && ![prefs integerForKey:@"Accepted"]);
        [prefs setObject:@"un esempio => prova\n@org.example.app=off" forKey:@"WritingConfig"];
        [prefs setBool:YES forKey:@"WritingStats"];
        configure();
        p.bundleIdentifier = @"org.example.app";
        p.text = @"Scrivo un esempi";
        p.selection = NSMakeRange(p.text.length,0);
        assert(![editor type:'o' client:p]);
        p.bundleIdentifier = @"org.example.other";
        assert([editor type:'o' client:p]);
        assert([editor choose:1 client:p] && [p.text isEqual:@"Scrivo prova "]);
        assert([prefs integerForKey:@"Accepted"] == 1);
        assert([editor type:27 client:p] && [p.text isEqual:@"Scrivo un esempio"]);
        assert([prefs integerForKey:@"Reverted"] == 1);
        p.text = @"Scrivo un esempi";
        p.selection = NSMakeRange(p.text.length,0);
        assert([editor type:'o' client:p]);
        p.reject = YES;
        [editor choose:1 client:p];
        assert([prefs integerForKey:@"Accepted"] == 1);
        OCPreferences *panels = [OCPreferences new];
        [panels editWriting:nil];
        [panels zeroCounts:nil];
        assert(![prefs integerForKey:@"Accepted"] && ![prefs integerForKey:@"Reverted"]);
        NSString *saved = [prefs stringForKey:@"WritingConfig"];
        panels.config.string = @"invalid rule";
        [panels saveWriting:nil];
        assert([[prefs stringForKey:@"WritingConfig"] isEqual:saved]);
        [panels.writing close];

        [panels openReview:nil];
        assert(!panels.draft.string.length && !panels.report.string.length);
        panels.draft.string = @"Un testo al fine di verificare la revisione.";
        [panels analyze:nil];
        assert(panels.report.string.length > 0 && !panels.report.editable);
        assert([panels.report.string isEqual:nativeString(Writing::Review(units(panels.draft.string)))]);
        panels.draft.string = [@"x" stringByPaddingToLength:16001 withString:@"x" startingAtIndex:0];
        [panels analyze:nil];
        assert([panels.report.string containsString:@"16.000"]);
        [panels.review close];
        assert(!panels.draft.string.length && !panels.report.string.length);
        assert(![prefs integerForKey:@"Accepted"] && ![prefs integerForKey:@"Reverted"]);
        [prefs removePersistentDomainForName:suite];
        puts("PASS: synthetic AppKit client, UTF-16, Space, undo, focus, selection, marked text and preferences");
    }
}
