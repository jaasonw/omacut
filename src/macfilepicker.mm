#include "macfilepicker.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QStandardPaths>

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

namespace {
// Shares the portal picker's catalog entries, so no string needs translating twice.
NSString *label(const char *text) {
    return QCoreApplication::translate("PortalFilePicker", text).toNSString();
}

NSArray<UTType *> *videoTypes() {
    NSMutableArray<UTType *> *types = [NSMutableArray arrayWithObject:UTTypeMovie];
    // mkv and webm don't conform to public.movie, so name them outright.
    for (NSString *ext in @[@"avi", @"m4v", @"mkv", @"mov", @"mp4", @"mpeg", @"mpg", @"webm"])
        if (UTType *type = [UTType typeWithFilenameExtension:ext])
            [types addObject:type];
    return types;
}

NSURL *folderUrl(const QString &path) {
    return [NSURL fileURLWithPath:path.toNSString() isDirectory:YES];
}

QString openFolder() {
    const QString videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    return QDir(videos).exists() ? videos : QDir::homePath();
}

// A sheet on the editor window keeps it modal like the portal dialog, without
// blocking Qt's event loop the way runModal would.
void present(NSSavePanel *panel, void (^done)(NSModalResponse)) {
    if (NSWindow *window = NSApp.keyWindow ?: NSApp.mainWindow)
        [panel beginSheetModalForWindow:window completionHandler:done];
    else
        [panel beginWithCompletionHandler:done];
}
}

void MacFilePicker::openVideo() {
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.message = label("Open Video File");
    panel.prompt = label("Open");
    panel.canChooseDirectories = NO;
    panel.allowsMultipleSelection = NO;
    panel.allowedContentTypes = videoTypes();
    panel.directoryURL = folderUrl(openFolder());

    QPointer<MacFilePicker> picker(this);
    present(panel, ^(NSModalResponse response) {
        if (response == NSModalResponseOK && picker && panel.URL)
            emit picker->openSelected(QUrl::fromNSURL(panel.URL));
    });
}

void MacFilePicker::exportVideo(const QUrl &suggestedUrl, const QList<int> &scaleHeights) {
    const QFileInfo target(suggestedUrl.toLocalFile());
    const bool isMkv = target.suffix().compare(QStringLiteral("mkv"), Qt::CaseInsensitive) == 0;
    UTType *mkvType = isMkv ? [UTType typeWithFilenameExtension:@"mkv"] : nil;

    NSSavePanel *panel = [NSSavePanel savePanel];
    panel.message = label("Save Video File");
    panel.prompt = label("Export");
    panel.allowedContentTypes = mkvType ? @[mkvType] : @[UTTypeMPEG4Movie];
    panel.directoryURL = folderUrl(target.absolutePath());
    panel.nameFieldStringValue = target.fileName().toNSString();

    // Only offered when there's a real downscale; the tag is the short-side height, 0 for Original.
    NSPopUpButton *quality = nil;
    if (!scaleHeights.isEmpty()) {
        quality = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
        [quality addItemWithTitle:label("Original")];
        quality.lastItem.tag = 0;
        for (const int height : scaleHeights) {
            [quality addItemWithTitle:[NSString stringWithFormat:@"%dp", height]];
            quality.lastItem.tag = height;
        }
        NSTextField *caption = [NSTextField labelWithString:label("Quality")];
        NSStackView *row = [NSStackView stackViewWithViews:@[caption, quality]];
        row.edgeInsets = NSEdgeInsetsMake(8, 16, 8, 16);
        [row setFrameSize:row.fittingSize];
        panel.accessoryView = row;
    }

    QPointer<MacFilePicker> picker(this);
    present(panel, ^(NSModalResponse response) {
        if (response == NSModalResponseOK && picker && panel.URL)
            emit picker->exportSelected(QUrl::fromNSURL(panel.URL),
                                        quality ? static_cast<int>(quality.selectedTag) : 0);
    });
}
