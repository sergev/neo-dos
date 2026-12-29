// SPDX-License-Identifier: GPL-2.0-or-later
// The Mac's menu bar for the MS-DOS window, tools/msdos_menu.h. SDL has made
// the application menu with Quit; the menus of the machine go behind it.
#include "msdos_menu.h"
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <deque>

using MsdosMenu::Action;
static std::deque<MsdosMenu::Request> requests;
static MsdosMenu::State shown;

@interface Neo98DosMenu : NSObject <NSMenuItemValidation>
@end
@implementation Neo98DosMenu
- (void)choose:(NSMenuItem *)item
{
    const Action action = (Action)item.tag;
    std::string path;
    if (action == Action::InsertFloppy || action == Action::InsertCdrom)
    {
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        panel.message = action == Action::InsertFloppy ? @"Choose the image of a floppy disk." : @"Choose the image of a CD-ROM.";
        NSMutableArray<UTType *> *types = [NSMutableArray array];
        for (NSString *extension in action == Action::InsertFloppy ? @[ @"img", @"ima", @"flp", @"vfd" ] : @[ @"iso", @"cue", @"chd" ])
            if (UTType *type = [UTType typeWithFilenameExtension:extension]) [types addObject:type];
        panel.allowedContentTypes = types;
        panel.allowsOtherFileTypes = YES;
        if ([panel runModal] != NSModalResponseOK || !panel.URL.fileSystemRepresentation) return;
        path = panel.URL.fileSystemRepresentation;
    }
    if (action == Action::LoadState && item.representedObject) path = [item.representedObject UTF8String];
    requests.push_back({action, path});
}
- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    switch ((Action)item.tag)
    {
    case Action::NextFloppy: return shown.several_floppies;
    case Action::EjectFloppy: return !shown.floppy.empty();
    case Action::EjectCdrom: return !shown.cdrom.empty();
    case Action::LoadState: return !shown.states.empty();
    case Action::ReleaseMouse: return shown.captured;
    case Action::Pause: item.state = shown.paused ? NSControlStateValueOn : NSControlStateValueOff; return YES;
    case Action::Fullscreen: item.state = shown.fullscreen ? NSControlStateValueOn : NSControlStateValueOff; return YES;
    default: return YES;
    }
}
@end

static Neo98DosMenu *target;
static NSMenuItem *eject_floppy, *eject_cdrom;
static NSMenu *states;

static NSMenuItem *Add(NSMenu *menu, NSString *title, Action action, NSString *key = @"", NSEventModifierFlags flags = NSEventModifierFlagCommand)
{
    NSMenuItem *item = [menu addItemWithTitle:title action:@selector(choose:) keyEquivalent:key];
    item.keyEquivalentModifierMask = flags;
    item.target = target;
    item.tag = (NSInteger)action;
    return item;
}
static NSMenu *Menu(NSString *title, NSInteger at)
{
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
    item.submenu = [[NSMenu alloc] initWithTitle:title];
    [NSApp.mainMenu insertItem:item atIndex:MIN(at, NSApp.mainMenu.numberOfItems)];
    return item.submenu;
}

namespace MsdosMenu
{
void Install()
{
    if (!NSApp || !NSApp.mainMenu || target) return;
    target = [Neo98DosMenu new];
    const NSEventModifierFlags shift = NSEventModifierFlagCommand | NSEventModifierFlagShift;
    NSMenu *edit = Menu(@"Edit", 1);
    Add(edit, @"Copy Screen Text", Action::CopyScreen, @"c");
    Add(edit, @"Paste", Action::Paste, @"v");
    NSMenu *disks = Menu(@"Disks", 2);
    Add(disks, @"Insert Floppy Disk…", Action::InsertFloppy, @"o");
    Add(disks, @"Next Floppy Disk", Action::NextFloppy, @"d");
    eject_floppy = Add(disks, @"Eject Floppy Disk", Action::EjectFloppy, @"e");
    [disks addItem:[NSMenuItem separatorItem]];
    Add(disks, @"Insert CD-ROM…", Action::InsertCdrom, @"o", shift);
    eject_cdrom = Add(disks, @"Eject CD-ROM", Action::EjectCdrom, @"e", shift);
    NSMenu *machine = Menu(@"Machine", 3);
    Add(machine, @"Pause", Action::Pause, @"p");
    Add(machine, @"Release Mouse (Control+Option)", Action::ReleaseMouse);
    Add(machine, @"Full Screen", Action::Fullscreen, @"f");
    [machine addItem:[NSMenuItem separatorItem]];
    Add(machine, @"Save State", Action::SaveState, @"s");
    Add(machine, @"Load Latest State…", Action::LoadState, @"l");
    NSMenuItem *list = [machine addItemWithTitle:@"Load State" action:nil keyEquivalent:@""];
    list.submenu = states = [[NSMenu alloc] initWithTitle:@"Load State"];
    [machine addItem:[NSMenuItem separatorItem]];
    Add(machine, @"Send Ctrl+Alt+Del", Action::CtrlAltDelete);
    Add(machine, @"Restart", Action::Restart, @"r", shift);
    Add(machine, @"Power Off", Action::PowerOff);
}
void Update(const State &state)
{
    if (!target) return;
    if (state.floppy != shown.floppy)
        eject_floppy.title = state.floppy.empty() ? @"Eject Floppy Disk" : [NSString stringWithFormat:@"Eject “%s”", state.floppy.c_str()];
    if (state.cdrom != shown.cdrom)
        eject_cdrom.title = state.cdrom.empty() ? @"Eject CD-ROM" : [NSString stringWithFormat:@"Eject “%s”", state.cdrom.c_str()];
    if (state.states != shown.states)
    {
        [states removeAllItems];
        for (const auto &name : state.states)
        {
            if (states.numberOfItems == 20) break;
            NSString *title = [NSString stringWithUTF8String:name.c_str()];
            if (title) Add(states, title, Action::LoadState).representedObject = title;
        }
    }
    shown = state;
}
Request Take()
{
    if (requests.empty()) return {};
    Request request = requests.front();
    requests.pop_front();
    return request;
}
} // namespace MsdosMenu
