// SPDX-License-Identifier: GPL-2.0-or-later
// The open panel of the Mac for src/window/dialogs.h.
#include "window/dialogs.h"
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

namespace MsdosDialogs
{
std::vector<std::string> Choose(Kind kind, const std::string &message, bool several)
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.message = [NSString stringWithUTF8String:message.c_str()];
    panel.allowsMultipleSelection = several;
    if (kind == Kind::Folder)
    {
        panel.canChooseDirectories = YES;
        panel.canChooseFiles = NO;
        panel.canCreateDirectories = YES;
        panel.prompt = @"Share";
    }
    else
    {
        NSMutableArray<UTType *> *types = [NSMutableArray array];
        for (NSString *extension in kind == Kind::Floppy ? @[ @"img", @"ima", @"flp", @"vfd" ] :
                                   kind == Kind::Setup  ? @[ @"iso", @"img", @"ima", @"flp", @"vfd" ] :
                                                          @[ @"iso", @"cue", @"chd" ])
            if (UTType *type = [UTType typeWithFilenameExtension:extension]) [types addObject:type];
        panel.allowedContentTypes = types;
        panel.allowsOtherFileTypes = YES;
    }
    std::vector<std::string> paths;
    if ([panel runModal] == NSModalResponseOK)
        for (NSURL *url in panel.URLs)
            if (url.fileSystemRepresentation) paths.push_back(url.fileSystemRepresentation);
    return paths;
}
} // namespace MsdosDialogs
