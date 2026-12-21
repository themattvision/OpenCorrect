#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#import <InputMethodKit/InputMethodKit.h>
#import <Carbon/Carbon.h>
#include "Session.h"
#include <cstring>

using namespace MacTyping;
static SuggestionEngine engine;
static NSUserDefaults *prefs;
static TypingMemory::Profile profile;
static NSUInteger generation;
static NSString *configuredApp;

static std::wstring units(NSString *value) {
    std::wstring result;
    result.reserve(value.length);
    for (NSUInteger i=0; i<value.length; ++i) result.push_back([value characterAtIndex:i]);
    return result;
}

// Cache the explicitly saved rules only. Read the host identifier, never
// the document name or URL, and invalidate stale offers on a host change.
static bool writingEnabled(id client) {
    NSString *app = [client respondsToSelector:@selector(bundleIdentifier)] ?
        [(id)client bundleIdentifier] : nil;
    if (![app isKindOfClass:NSString.class] || app.length > 255) app = @"";
    if (![configuredApp isEqualToString:app]) {
        ++generation;
        configuredApp = [app copy];
        NSString *config = [prefs stringForKey:@"WritingConfig"] ?: @"";
        Writing::Options options;
        if (config.length > 4096 || !Writing::Parse(units(config),units(app),options)) {
            options = {};
            options.mode = Writing::Mode::Off;
        }
        engine.SetWriting(options);
    }
    return !engine.WritingOff();
}

static void configure() {
    configuredApp = nil;
    ++generation;
    // Personal is on by default: an Esc undo is kept locally and encrypted, so the word is not corrected again.
    [prefs registerDefaults:@{@"Enabled":@YES, @"Bar":@YES, @"Mobile":@YES, @"Personal":@YES}];
    profile = {};
    if (![prefs boolForKey:@"Personal"]) return;
    NSData *data = [prefs dataForKey:@"Profile"];
    if (data.length == sizeof(profile.entries))
        std::memcpy(profile.entries.data(), data.bytes, data.length);
}

static void resetMemory() {
    ++generation;
    profile = {};
    [prefs removeObjectForKey:@"Profile"];
}

static NSString *nativeString(const std::wstring &s) {
    auto bytes = WideToUtf8(s);
    return [[NSString alloc] initWithBytes:bytes.data() length:bytes.size() encoding:NSUTF8StringEncoding];
}

static bool allowed(id client) {
    if (!client || IsSecureEventInputEnabled() || ![prefs boolForKey:@"Enabled"]) return false;
    if (!writingEnabled(client)) return false;
    if ([client respondsToSelector:@selector(hasMarkedText)] && [client hasMarkedText]) return false;
    NSRange mr = [(id<IMKTextInput>)client markedRange];
    // IMK can return NSNotFound for both fields when there is no marked text.
    return mr.location == NSNotFound || mr.length == 0;
}

// Never request a full document. Read at most 96 UTF-16 units before an
// insertion point. Defer to the host for selections and mid-word edits.
static bool snapshot(id<IMKTextInput> client, std::wstring &text, NSUInteger &pos) {
    if (!allowed(client)) return false;
    NSRange sel = [client selectedRange];
    if (sel.length || sel.location == NSNotFound || sel.location > NSIntegerMax-256) return false;
    pos = sel.location;
    NSUInteger count = MIN(pos, 96UL);
    text.clear();
    if (count) {
        NSString *s = [client attributedSubstringFromRange:NSMakeRange(pos-count, count)].string;
        if (s.length != count) return false;
        text.reserve(count);
        for (NSUInteger i=0; i<count; ++i) text.push_back([s characterAtIndex:i]);
    }
    if ([(id)client respondsToSelector:@selector(length)] && [client length] > (NSInteger)pos) {
        NSString *after = [client attributedSubstringFromRange:NSMakeRange(pos,1)].string;
        if (after.length != 1 || ![[NSCharacterSet whitespaceAndNewlineCharacterSet]
                                    characterIsMember:[after characterAtIndex:0]]) return false;
    }
    return YES;
}

@interface OCEditor : NSObject {
@public
    Session state;
    NSUInteger cursor;
    NSUInteger revision;
}
- (BOOL)type:(wchar_t)c client:(id)client;
- (BOOL)choose:(NSUInteger)i client:(id)client;
@end

@implementation OCEditor
- (BOOL)apply:(const Edit &)e client:(id<IMKTextInput>)client text:(std::wstring &)text
     position:(NSUInteger)pos {
    if (e.insert.empty() || e.remove > text.size()) { state = {}; return NO; }
    NSString *value = nativeString(e.insert);
    NSRange target = e.remove ? NSMakeRange(pos-e.remove,e.remove) : NSMakeRange(NSNotFound,0);
    if (!value || !NSEqualRanges([client selectedRange], NSMakeRange(pos,0)) || !allowed(client)) {
        state = {};
        return NO;
    }
    // A client may reject a replacement or normalize text. Do not retry
    // ambiguously delivered edits or learn anything until we see the result.
    state = {};
    [client insertText:value replacementRange:target];
    text.replace(text.size()-e.remove,e.remove,e.insert);
    if (text.size()>96) text.erase(0,text.size()-96);
    std::wstring actual;
    if (!snapshot(client,actual,cursor) || cursor != pos-e.remove+value.length || !actual.ends_with(text))
        return YES;
    if ([prefs boolForKey:@"WritingStats"] && (e.reverted || !e.original.empty())) {
        NSString *key = e.reverted ? @"Reverted" : @"Accepted";
        NSInteger previous = [prefs integerForKey:key];
        if (previous < NSIntegerMax) [prefs setInteger:previous+1 forKey:key];
    }
    if (e.learn && [prefs boolForKey:@"Personal"]) {
        profile.Add(e.learn);
        [prefs setObject:[NSData dataWithBytes:profile.entries.data() length:sizeof(profile.entries)]
                  forKey:@"Profile"];
    }
    state.update(engine,profile,actual,cursor,[prefs boolForKey:@"Mobile"]);
    state.applied(e);
    revision = generation;
    return YES;
}
- (BOOL)type:(wchar_t)c client:(id)client {
    std::wstring text;
    NSUInteger pos;
    if (!snapshot(client,text,pos)) { state = {}; return NO; }
    if (generation != revision || !state.matches(text,pos)) {
        state = {};
        // Some clients report the new selection only on the next key event.
        // Recompute from the verified current text, never from a stale offer.
        if (c == L' ' && !text.empty())
            state.update(engine,profile,text,pos,[prefs boolForKey:@"Mobile"]);
    }
    auto edit = state.key(c);
    if ((c == 27 || c == 127) && edit.insert.empty()) {
        bool visible = c == 27 && !state.labels[1].empty() && [prefs boolForKey:@"Bar"];
        state = {};
        return visible;
    }
    BOOL handled = [self apply:edit client:client text:text position:pos];
    if (c == 27 || c == 127) state = {};
    return handled;
}
- (BOOL)choose:(NSUInteger)i client:(id)client {
    std::wstring text;
    NSUInteger pos;
    if (!snapshot(client,text,pos) || revision != generation || !state.matches(text,pos)) {
        state = {};
        return NO;
    }
    auto edit = state.pick(i);
    return [self apply:edit client:client text:text position:pos];
}
@end

// Plain local editors. No spelling provider, smart substitutions or
// automatic services should change the user's rules or review input.
static NSTextView *localEditor(NSView *parent, NSRect bounds, BOOL editable) {
    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:bounds];
    scroll.hasVerticalScroller = YES;
    scroll.borderType = NSBezelBorder;
    NSSize size = scroll.contentSize;
    NSTextView *view = [[NSTextView alloc] initWithFrame:NSMakeRect(0,0,size.width,size.height)];
    view.verticallyResizable = YES;
    view.horizontallyResizable = NO;
    view.autoresizingMask = NSViewWidthSizable;
    view.textContainer.widthTracksTextView = YES;
    view.textContainerInset = NSMakeSize(6,6);
    view.richText = NO;
    view.allowsUndo = NO;
    view.importsGraphics = NO;
    view.automaticTextReplacementEnabled = NO;
    view.automaticQuoteSubstitutionEnabled = NO;
    view.automaticDashSubstitutionEnabled = NO;
    view.automaticSpellingCorrectionEnabled = NO;
    view.continuousSpellCheckingEnabled = NO;
    view.automaticTextCompletionEnabled = NO;
    view.writingToolsBehavior = NSWritingToolsBehaviorNone;
    view.editable = editable;
    view.font = [NSFont systemFontOfSize:14];
    scroll.documentView = view;
    [parent addSubview:scroll];
    return view;
}

static NSPanel *localPanel(NSString *title) {
    NSPanel *window = [[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,580,510)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
        backing:NSBackingStoreBuffered defer:NO];
    window.title = title;
    window.releasedWhenClosed = NO;
    window.hidesOnDeactivate = NO;
    [window center];
    return window;
}

@interface OCPreferences : NSObject <NSWindowDelegate>
@property(strong) NSPanel *panel;
@property(strong) NSPanel *writing;
@property(strong) NSTextView *config;
@property(strong) NSTextField *status;
@property(strong) NSTextField *counts;
@property(strong) NSPanel *review;
@property(strong) NSTextView *draft;
@property(strong) NSTextView *report;
@end

@implementation OCPreferences
- (void)setBarVisible:(BOOL)visible {
    [prefs setBool:visible forKey:@"Bar"];
    for (NSView *stack in _panel.contentView.subviews)
        for (NSView *v in stack.subviews)
            if ([v.identifier isEqual:@"Bar"] && [v isKindOfClass:NSButton.class])
                ((NSButton *)v).state = visible ? NSControlStateValueOn : NSControlStateValueOff;
    if (!visible) [NSNotificationCenter.defaultCenter postNotificationName:@"OCHideBar" object:nil];
}
- (void)toggle:(NSButton *)button {
    if ([button.identifier isEqual:@"Bar"]) { [self setBarVisible:button.state == NSControlStateValueOn]; return; }
    [prefs setBool:button.state == NSControlStateValueOn forKey:button.identifier];
    configure();
}
- (void)reset:(id)sender {
    NSAlert *alert = [NSAlert new];
    alert.messageText = @"Azzera la memoria personale?";
    alert.informativeText = @"Le preferenze apprese su questo Mac saranno eliminate.";
    [alert addButtonWithTitle:@"Annulla"];
    [alert addButtonWithTitle:@"Azzera"];
    [alert beginSheetModalForWindow:_panel completionHandler:^(NSModalResponse result) {
        if (result == NSAlertSecondButtonReturn) resetMemory();
    }];
}
- (void)refreshCounts {
    _counts.stringValue = [NSString stringWithFormat:@"Correzioni applicate %ld · Annullate %ld",
        (long)[prefs integerForKey:@"Accepted"], (long)[prefs integerForKey:@"Reverted"]];
}
- (void)zeroCounts:(id)sender {
    [prefs removeObjectForKey:@"Accepted"];
    [prefs removeObjectForKey:@"Reverted"];
    [self refreshCounts];
}
- (void)saveWriting:(id)sender {
    Writing::Options options;
    NSString *config = _config.string;
    if (config.length > 4096 || !Writing::Parse(units(config),L"",options)) {
        _status.stringValue = @"Verifica le regole e il limite di 4096 caratteri.";
        return;
    }
    [prefs setObject:config forKey:@"WritingConfig"];
    configure();
    _status.stringValue = @"Regole salvate su questo Mac.";
}
- (void)editWriting:(id)sender {
    if (!_writing) {
        _writing = localPanel(@"Regole e statistiche");
        NSView *body = _writing.contentView;
        NSTextView *guide = localEditor(body,NSMakeRect(20,370,540,120),NO);
        guide.string = [nativeString(Writing::Help()) stringByAppendingString:
            @"\nSu Mac usa l’identificativo dell’app, ad esempio @com.apple.mail=professionale"];
        _config = localEditor(body,NSMakeRect(20,166,540,192),YES);
        _config.string = [prefs stringForKey:@"WritingConfig"] ?: @"";
        [_config setAccessibilityLabel:@"Regole di scrittura"];
        _status = [NSTextField labelWithString:@""];
        _status.frame = NSMakeRect(20,128,400,24);
        [body addSubview:_status];
        NSButton *save = [NSButton buttonWithTitle:@"Salva regole" target:self action:@selector(saveWriting:)];
        save.frame = NSMakeRect(424,122,140,34);
        [body addSubview:save];
        NSButton *stats = [NSButton checkboxWithTitle:@"Conta sul Mac le correzioni applicate e annullate"
            target:self action:@selector(toggle:)];
        stats.identifier = @"WritingStats";
        stats.state = [prefs boolForKey:stats.identifier] ? NSControlStateValueOn : NSControlStateValueOff;
        stats.frame = NSMakeRect(20,74,540,26);
        [body addSubview:stats];
        _counts = [NSTextField labelWithString:@""];
        _counts.frame = NSMakeRect(20,25,368,22);
        [body addSubview:_counts];
        NSButton *clear = [NSButton buttonWithTitle:@"Azzera contatori" target:self action:@selector(zeroCounts:)];
        clear.frame = NSMakeRect(396,20,168,34);
        [body addSubview:clear];
    }
    [self refreshCounts];
    [_writing makeKeyAndOrderFront:nil];
}
- (void)analyze:(id)sender {
    NSString *input = _draft.string;
    if (input.length > 16000) {
        _report.string = @"Inserisci al massimo 16.000 caratteri.";
        return;
    }
    _report.string = nativeString(Writing::Review(units(input))) ?: @"";
    [_report scrollRangeToVisible:NSMakeRange(0,0)];
}
- (void)clearReview:(id)sender {
    _draft.string = @"";
    _report.string = @"";
}
- (void)windowWillClose:(NSNotification *)event {
    if (event.object == _review) [self clearReview:nil];
}
- (void)openReview:(id)sender {
    if (!_review) {
        _review = localPanel(@"Revisione del testo");
        _review.delegate = self;
        NSView *body = _review.contentView;
        NSTextField *hint = [NSTextField labelWithString:
            @"Scrivi o incolla fino a 16.000 caratteri. Chiudendo la finestra il testo si cancella."];
        hint.frame = NSMakeRect(20,468,540,24);
        [body addSubview:hint];
        _draft = localEditor(body,NSMakeRect(20,290,540,170),YES);
        [_draft setAccessibilityLabel:@"Testo da rivedere"];
        _report = localEditor(body,NSMakeRect(20,20,540,210),NO);
        [_report setAccessibilityLabel:@"Risultato della revisione"];
        NSButton *start = [NSButton buttonWithTitle:@"Analizza" target:self action:@selector(analyze:)];
        start.frame = NSMakeRect(432,242,132,34);
        [body addSubview:start];
        NSButton *clear = [NSButton buttonWithTitle:@"Svuota" target:self action:@selector(clearReview:)];
        clear.frame = NSMakeRect(16,242,104,34);
        [body addSubview:clear];
    }
    [_review makeKeyAndOrderFront:nil];
    [_review makeFirstResponder:_draft];
}
- (void)open {
    if (!_panel) {
        _panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,460,440)
            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
            backing:NSBackingStoreBuffered defer:NO];
        _panel.title = @"OpenCorrect";
        _panel.releasedWhenClosed = NO;
        _panel.hidesOnDeactivate = NO;
        NSStackView *stack = [NSStackView new];
        stack.orientation = NSUserInterfaceLayoutOrientationVertical;
        stack.alignment = NSLayoutAttributeLeading;
        stack.spacing = 14;
        stack.translatesAutoresizingMaskIntoConstraints = NO;
        [_panel.contentView addSubview:stack];
        [stack.leadingAnchor constraintEqualToAnchor:_panel.contentView.leadingAnchor constant:24].active = YES;
        [stack.topAnchor constraintEqualToAnchor:_panel.contentView.topAnchor constant:22].active = YES;
        NSTextField *header = [NSTextField labelWithString:@"Scrittura in italiano"];
        header.font = [NSFont systemFontOfSize:22 weight:NSFontWeightSemibold];
        [stack addArrangedSubview:header];
        NSArray *keys = @[@"Enabled", @"Bar", @"Mobile", @"Personal"];
        NSArray *titles = @[@"Correggi mentre scrivo", @"Mostra la barra dei suggerimenti",
            @"Completa con Spazio e proponi la parola successiva", @"Memoria personale"];
        for (NSUInteger i=0; i<keys.count; ++i) {
            NSButton *b = [NSButton checkboxWithTitle:titles[i] target:self action:@selector(toggle:)];
            b.identifier = keys[i];
            b.state = [prefs boolForKey:keys[i]] ? NSControlStateValueOn : NSControlStateValueOff;
            [stack addArrangedSubview:b];
        }
        NSTextField *hint = [NSTextField wrappingLabelWithString:
            @"Scelte, punteggiatura e correzioni annullate con Esc restano su questo Mac. Disattivare la memoria conserva i dati."];
        hint.textColor = NSColor.secondaryLabelColor;
        hint.font = [NSFont systemFontOfSize:12];
        [hint.widthAnchor constraintEqualToConstant:354].active = YES;
        [stack addArrangedSubview:hint];
        [stack addArrangedSubview:[NSButton buttonWithTitle:@"Azzera memoria…" target:self action:@selector(reset:)]];
        [stack addArrangedSubview:[NSButton buttonWithTitle:@"Regole e statistiche…" target:self action:@selector(editWriting:)]];
        [stack addArrangedSubview:[NSButton buttonWithTitle:@"Revisione del testo…" target:self action:@selector(openReview:)]];
        [_panel center];
    }
    [NSApp activate];
    [_panel makeKeyAndOrderFront:nil];
}
@end

static OCPreferences *settings;

@interface OCBar : NSPanel
@property(copy) NSArray<NSButton *> *choices;
@property BOOL showing;
@property NSUInteger transition;
- (void)present:(BOOL)visible;
@end
@implementation OCBar
- (BOOL)canBecomeKey { return NO; }
- (BOOL)canBecomeMain { return NO; }
- (instancetype)init {
    self = [super initWithContentRect:NSMakeRect(0,0,360,44)
        styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
        backing:NSBackingStoreBuffered defer:NO];
    if (self) {
        self.opaque = NO;
        self.backgroundColor = NSColor.clearColor;
        self.hasShadow = YES;
        self.hidesOnDeactivate = NO;
        self.level = NSPopUpMenuWindowLevel;
        self.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
            NSWindowCollectionBehaviorFullScreenAuxiliary | NSWindowCollectionBehaviorTransient;
        NSVisualEffectView *glass = [[NSVisualEffectView alloc] initWithFrame:self.contentView.bounds];
        glass.material = NSVisualEffectMaterialPopover;
        glass.state = NSVisualEffectStateActive;
        glass.wantsLayer = YES;
        glass.layer.cornerRadius = 16;
        glass.layer.masksToBounds = YES;
        self.contentView = glass;
        NSMutableArray *buttons = [NSMutableArray array];
        for (NSInteger i=0; i<3; ++i) {
            NSButton *button = [NSButton buttonWithTitle:@"" target:nil action:nil];
            button.bordered = NO;
            button.focusRingType = NSFocusRingTypeNone;
            button.tag = i;
            button.cell.lineBreakMode = NSLineBreakByTruncatingTail;
            [glass addSubview:button];
            [buttons addObject:button];
        }
        _choices = buttons;
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(hideBar:) name:@"OCHideBar" object:nil];
    }
    return self;
}
- (void)hideBar:(NSNotification *)note { [self present:NO]; }
- (void)present:(BOOL)visible {
    if (_showing == visible && (!visible || self.visible)) return;
    _showing = visible;
    NSUInteger token = ++_transition;
    self.ignoresMouseEvents = !visible;
    if (visible && !self.visible) { self.alphaValue = 0; [self orderFrontRegardless]; }
    [NSAnimationContext runAnimationGroup:^(NSAnimationContext *context) {
        context.duration = NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion ? 0 : 0.13;
        context.timingFunction = [CAMediaTimingFunction functionWithName:kCAMediaTimingFunctionEaseInEaseOut];
        self.animator.alphaValue = visible ? 1 : 0;
    } completionHandler:^{
        if (!visible && self.transition == token) [self orderOut:nil];
    }];
}
@end

@interface OCController : IMKInputController
@property(strong) OCEditor *editor;
@property(strong) OCBar *bar;
@end

@implementation OCController
- (void)clearSession {
    [_bar present:NO];
    _editor = nil;
}
- (void)activateServer:(id)sender {
    [super activateServer:sender];
    [self clearSession];
}
- (void)deactivateServer:(id)sender {
    [self clearSession];
    [super deactivateServer:sender];
}
- (void)inputControllerWillClose {
    [self clearSession];
    _bar = nil;
    [super inputControllerWillClose];
}
- (void)hidePalettes { [_bar present:NO]; }
- (void)showPreferences:(id)sender {
    [self clearSession];
    [settings open];
}
- (void)toggleBar:(id)sender {
    [settings setBarVisible:![prefs boolForKey:@"Bar"]];
}
- (NSMenu *)menu {
    NSMenu *menu = [[NSMenu alloc] initWithTitle:@"OpenCorrect"];
    NSMenuItem *barItem = [menu addItemWithTitle:@"Mostra suggerimenti mentre scrivo" action:@selector(toggleBar:) keyEquivalent:@""];
    barItem.target = self;
    barItem.state = [prefs boolForKey:@"Bar"] ? NSControlStateValueOn : NSControlStateValueOff;
    NSMenuItem *item = [menu addItemWithTitle:@"Impostazioni OpenCorrect…" action:@selector(showPreferences:) keyEquivalent:@""];
    item.target = self;
    return menu;
}
- (void)refresh:(id<IMKTextInput>)client {
    if (!_editor || ![prefs boolForKey:@"Bar"] || !allowed(client) ||
        (_editor->state.labels[1].empty() && _editor->state.labels[2].empty())) {
        [_bar present:NO];
        return;
    }
    NSRect caret = NSZeroRect;
    [client attributesForCharacterIndex:_editor->cursor lineHeightRectangle:&caret];
    if (caret.size.height <= 0) { [_bar present:NO]; return; }
    NSScreen *screen = nil;
    for (NSScreen *s in NSScreen.screens)
        if (NSIntersectsRect(NSInsetRect(caret,-1,-1), s.frame)) { screen = s; break; }
    if (!screen) { [_bar present:NO]; return; }
    if (!_bar) {
        _bar = [OCBar new];
        for (NSButton *b in _bar.choices) { b.target = self; b.action = @selector(choose:); }
    }
    NSRect area = screen.visibleFrame;
    CGFloat width = 6;
    for (int i=0; i<3; ++i) {
        NSString *word = nativeString(_editor->state.labels[i]) ?: @"";
        NSButton *b = _bar.choices[i];
        BOOL active = i == 1 && _editor->state.active;
        b.title = word;
        b.enabled = word.length > 0;
        b.font = [NSFont systemFontOfSize:15 weight:active ? NSFontWeightBold : NSFontWeightMedium];
        b.contentTintColor = active ? NSColor.controlAccentColor : NSColor.labelColor;
        CGFloat w = word.length ? MIN(220,MAX(64,ceil([word sizeWithAttributes:@{NSFontAttributeName:b.font}].width)+26)) : 0;
        b.frame = NSMakeRect(width,0,w,44);
        width += w;
    }
    width += 6;
    CGFloat x = MAX(NSMinX(area), MIN(NSMaxX(area)-width,NSMinX(caret)-width/2));
    CGFloat y = NSMaxY(caret)+7;
    if (y+44>NSMaxY(area)) y = NSMinY(caret)-51;
    [_bar setFrame:NSMakeRect(x,MAX(NSMinY(area),y),width,44) display:YES];
    [_bar present:YES];
}
- (void)choose:(NSButton *)sender {
    @try {
        if (!_editor || ![_editor choose:sender.tag client:self.client]) {
            [self clearSession];
            return;
        }
        [self refresh:self.client];
    } @catch (NSException *exception) { [self clearSession]; }
}
- (NSUInteger)recognizedEvents:(id)sender { return NSEventMaskKeyDown; }
- (BOOL)handleEvent:(NSEvent *)event client:(id)sender {
    BOOL handled = NO;
    @try {
        if (event.type != NSEventTypeKeyDown || [NSApp.keyWindow isEqual:settings.panel] ||
            [NSApp.keyWindow isEqual:settings.writing] || [NSApp.keyWindow isEqual:settings.review] ||
            (event.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl |
                                    NSEventModifierFlagOption | NSEventModifierFlagFunction)) ||
            IsSecureEventInputEnabled() || event.characters.length != 1) {
            [self clearSession];
            return NO;
        }
        unichar c = [event.characters characterAtIndex:0];
        if (c != 27 && c != 127 && (c < 32 || (c >= 0xD800 && c <= 0xF8FF))) {
            [self clearSession];
            return NO;
        }
        if (!_editor) _editor = [OCEditor new];
        handled = [_editor type:c client:sender];
        [self refresh:sender];
    } @catch (NSException *exception) { [self clearSession]; }
    return handled;
}
@end

#ifndef OC_TESTING
int main(int argc, char **argv) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSBundle *bundle = NSBundle.mainBundle;
        NSString *dir = [bundle.resourcePath stringByAppendingString:@"/dictionaries/"];
        if (!engine.Load(Utf8ToWide(dir.fileSystemRepresentation),L"it_IT")) return 1;
        prefs = NSUserDefaults.standardUserDefaults;
        configure();
        settings = [OCPreferences new];
        IMKServer *server __attribute__((objc_precise_lifetime)) =
            [[IMKServer alloc] initWithName:[bundle objectForInfoDictionaryKey:@"InputMethodConnectionName"]
                          bundleIdentifier:bundle.bundleIdentifier];
        if (!server) return 3;
        if (argc == 2 && !strcmp(argv[1],"--check")) {
            OCBar *bar = [OCBar new];
            auto words = engine.NextItalian(L"Abbiamo ");
            if (bar.choices.count != 3 || words.empty() || words.front() != L"bisogno") return 2;
            puts("PASS: IMKServer, AppKit suggestion panel and bundled Italian model");
            return 0;
        }
        [NSApp run];
    }
    return 0;
}
#endif
