/*****************************************************************************
 * VLCLibraryHomeViewCustomizationController.m: MacOS X interface module
 *****************************************************************************
 * Copyright (C) 2026 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#import "VLCLibraryHomeViewCustomizationController.h"

#import "extensions/NSString+Helpers.h"

#import "library/home-library/VLCLibraryHomeSection.h"

#import "views/VLCUIUnits.h"

@implementation VLCLibraryHomeViewCustomizationController
{
    NSPopover *_popover;
    NSMutableArray<NSButton *> *_sectionCheckboxes;
}

- (void)showPopoverRelativeToView:(NSView *)view
{
    if (view == nil) {
        return;
    }
    if (_popover == nil) {
        [self setupPopover];
    }
    [self refreshCheckboxStates];
    [_popover showRelativeToRect:view.bounds ofView:view preferredEdge:NSRectEdgeMaxY];
}

- (void)close
{
    [_popover close];
}

- (void)setupPopover
{
    _popover = [[NSPopover alloc] init];
    _popover.behavior = NSPopoverBehaviorTransient;
    _popover.animates = YES;

    NSViewController * const viewController = [[NSViewController alloc] init];
    viewController.view = [self buildContentView];
    _popover.contentViewController = viewController;
}

- (NSView *)buildContentView
{
    NSStackView * const stack = [[NSStackView alloc] initWithFrame:NSZeroRect];
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    stack.alignment = NSLayoutAttributeLeading;
    stack.spacing = VLCUIUnits.smallSpacing;
    stack.edgeInsets = NSEdgeInsetsMake(VLCUIUnits.largeSpacing,
                                        VLCUIUnits.largeSpacing,
                                        VLCUIUnits.largeSpacing,
                                        VLCUIUnits.largeSpacing);

    NSTextField * const titleLabel = [NSTextField labelWithString:_NS("Customize Home")];
    titleLabel.font = [NSFont boldSystemFontOfSize:[NSFont systemFontSize]];
    [stack addArrangedSubview:titleLabel];

    NSTextField * const detailLabel =
        [NSTextField wrappingLabelWithString:_NS("Select the sections to show on the Home page.")];
    detailLabel.font = [NSFont systemFontOfSize:[NSFont smallSystemFontSize]];
    detailLabel.textColor = NSColor.secondaryLabelColor;
    [stack addArrangedSubview:detailLabel];

    [stack setCustomSpacing:VLCUIUnits.mediumSpacing afterView:detailLabel];

    _sectionCheckboxes = [NSMutableArray array];
    for (NSNumber * const section in VLCLibraryHomeSection.allSections) {
        NSString * const title = [VLCLibraryHomeSection displayNameForSection:section.unsignedIntegerValue];
        NSButton * const checkbox = [NSButton checkboxWithTitle:title
                                                         target:self
                                                         action:@selector(toggleSection:)];
        checkbox.tag = section.integerValue;
        [_sectionCheckboxes addObject:checkbox];
        [stack addArrangedSubview:checkbox];
    }

    [stack setCustomSpacing:VLCUIUnits.mediumSpacing afterView:_sectionCheckboxes.lastObject];

    NSButton * const restoreButton = [NSButton buttonWithTitle:_NS("Restore Defaults")
                                                        target:self
                                                        action:@selector(restoreDefaults:)];
    [stack addArrangedSubview:restoreButton];

    [stack.widthAnchor constraintEqualToConstant:280.].active = YES;
    return stack;
}

- (void)refreshCheckboxStates
{
    for (NSButton * const checkbox in _sectionCheckboxes) {
        const BOOL enabled = [VLCLibraryHomeSection isSectionEnabled:(VLCLibraryHomeSectionType)checkbox.tag];
        checkbox.state = enabled ? NSControlStateValueOn : NSControlStateValueOff;
    }
}

- (void)toggleSection:(NSButton *)sender
{
    [VLCLibraryHomeSection setSection:(VLCLibraryHomeSectionType)sender.tag
                              enabled:sender.state == NSControlStateValueOn];
}

- (void)restoreDefaults:(__unused id)sender
{
    [VLCLibraryHomeSection restoreDefaultSections];
    [self refreshCheckboxStates];
}

@end
