/*****************************************************************************
 * VLCLibraryVideoCollectionViewsStackViewController.m: MacOS X interface module
 *****************************************************************************
 * Copyright (C) 2022 VLC authors and VideoLAN
 *
 * Authors: Claudio Cambra <developer@claudiocambra.com>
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

#import "VLCLibraryHomeViewStackViewController.h"

#import "extensions/NSString+Helpers.h"
#import "extensions/NSView+VLCAdditions.h"

#import "library/VLCLibraryCollectionViewDelegate.h"
#import "library/VLCLibraryCollectionViewFlowLayout.h"
#import "library/VLCLibraryCollectionViewSupplementaryElementView.h"
#import "library/VLCLibraryController.h"
#import "library/VLCLibraryItemPresentingCapable.h"
#import "library/VLCLibraryModel.h"

#import "library/home-library/VLCLibraryHomeSection.h"
#import "library/home-library/VLCLibraryHomeViewActionsView.h"
#import "library/home-library/VLCLibraryHomeViewCustomizationController.h"
#import "library/home-library/VLCLibraryHomeViewAudioCarouselContainerView.h"
#import "library/home-library/VLCLibraryHomeViewBrowseCarouselContainerView.h"
#import "library/home-library/VLCLibraryHomeViewContainerView.h"
#import "library/home-library/VLCLibraryHomeViewRecentlyAddedCarouselContainerView.h"
#import "library/home-library/VLCLibraryHomeViewVideoCarouselContainerView.h"
#import "library/home-library/VLCLibraryHomeViewVideoContainerView.h"
#import "library/home-library/VLCLibraryHomeViewVideoGridContainerView.h"

#import "library/VLCLibraryMediaGroupDescriptor.h"
#import "library/VLCLibrarySegment.h"
#import "library/VLCLibraryWindow.h"
#import "library/VLCLibraryWindowSplitViewController.h"
#import "library/VLCLibraryWindowNavigationSidebarViewController.h"

#import "main/VLCMain.h"

#import "views/VLCSubScrollView.h"
#import "views/VLCUIUnits.h"

@interface VLCLibraryHomeViewStackViewController()
{
    NSMutableArray<NSView<VLCLibraryHomeViewContainerView> *> *_containers;
    VLCLibraryHomeViewCustomizationController *_customizationController;
}
@end

@implementation VLCLibraryHomeViewStackViewController

- (instancetype)init
{
    self = [super init];
    if (self) {
        [self setup];
    }
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
}

- (void)setup
{
    NSNotificationCenter * const notificationCenter = NSNotificationCenter.defaultCenter;
    [notificationCenter addObserver:self
                           selector:@selector(audioRecentsChanged:)
                               name:VLCLibraryModelRecentAudioMediaListReset
                             object:nil];
    [notificationCenter addObserver:self
                           selector:@selector(audioRecentsChanged:)
                               name:VLCLibraryModelRecentAudioMediaItemDeleted
                             object:nil];
    [notificationCenter addObserver:self
                           selector:@selector(sectionsChanged:)
                               name:VLCLibraryHomeSectionsDidChangeNotification
                             object:nil];
    [notificationCenter addObserver:self
                           selector:@selector(sectionsChanged:)
                               name:NSUserDefaultsDidChangeNotification
                             object:nil];

    _containers = [NSMutableArray array];
    [self setupCustomizationView];
    [self generateCustomContainers];
    [self generateGenericCollectionViewContainers];
}

- (void)setupCustomizationView
{
    _customizationController = [[VLCLibraryHomeViewCustomizationController alloc] init];

    _customizationView = [[NSView alloc] initWithFrame:NSZeroRect];
    _customizationView.translatesAutoresizingMaskIntoConstraints = NO;

    NSButton * const customizeButton = [[NSButton alloc] initWithFrame:NSZeroRect];
    customizeButton.translatesAutoresizingMaskIntoConstraints = NO;
    customizeButton.title = _NS("Customize Home");
    customizeButton.bezelStyle = NSBezelStyleRounded;
    customizeButton.controlSize = NSControlSizeSmall;
    customizeButton.font = [NSFont systemFontOfSize:[NSFont smallSystemFontSize]];
    customizeButton.target = self;
    customizeButton.action = @selector(showCustomizationPopover:);
    if (@available(macOS 11.0, *)) {
        customizeButton.image = [NSImage imageWithSystemSymbolName:@"slider.horizontal.3"
                                          accessibilityDescription:_NS("Customize Home")];
        customizeButton.imagePosition = NSImageLeft;
    }
    [customizeButton setContentHuggingPriority:NSLayoutPriorityRequired
                                forOrientation:NSLayoutConstraintOrientationHorizontal];
    [_customizationView addSubview:customizeButton];
    [NSLayoutConstraint activateConstraints:@[
        [customizeButton.trailingAnchor constraintEqualToAnchor:_customizationView.trailingAnchor],
        [customizeButton.topAnchor constraintEqualToAnchor:_customizationView.topAnchor],
        [customizeButton.bottomAnchor constraintEqualToAnchor:_customizationView.bottomAnchor],
        [customizeButton.leadingAnchor constraintGreaterThanOrEqualToAnchor:_customizationView.leadingAnchor],
    ]];
}

- (void)showCustomizationPopover:(NSButton *)sender
{
    [_customizationController showPopoverRelativeToView:sender];
}

- (void)sectionsChanged:(__unused NSNotification *)notification
{
    [self updateVisibleSections];
}

- (void)generateCustomContainers
{
    _actionsView = [VLCLibraryHomeViewActionsView fromNibWithOwner:self];
    _recentsView = [[VLCLibraryHomeViewVideoCarouselContainerView alloc] init];
    self.recentsView.videoGroup = VLCMediaLibraryParentGroupTypeRecentVideos;
    [_containers addObject:self.recentsView];

    _recentlyAddedVideosView = [[VLCLibraryHomeViewRecentlyAddedCarouselContainerView alloc]
        initWithGroup:VLCMediaLibraryParentGroupTypeRecentlyAddedVideos];
    [_containers addObject:self.recentlyAddedVideosView];
    _recentlyAddedAudioView = [[VLCLibraryHomeViewRecentlyAddedCarouselContainerView alloc]
        initWithGroup:VLCMediaLibraryParentGroupTypeRecentlyAddedAudios];
    [_containers addObject:self.recentlyAddedAudioView];
    _browseView = [[VLCLibraryHomeViewBrowseCarouselContainerView alloc] init];
    [_containers addObject:self.browseView];

    [self updateAudioRecentsContainer];
}

- (BOOL)recentAudioMediaPresent
{
    VLCLibraryModel * const model = VLCMain.sharedInstance.libraryController.libraryModel;
    return model.numberOfRecentAudioMedia > 0;
}

- (void)removeRecentItemsContainer:(NSView<VLCLibraryHomeViewContainerView> *)container
{
    NSStackView * const stackView = self.collectionsStackView;
    if (stackView != nil && [stackView.arrangedSubviews containsObject:container]) {
        [stackView removeConstraints:container.constraintsWithSuperview];
        [stackView removeArrangedSubview:container];
        [container removeFromSuperview];
    }
    [container disconnect];
    [_containers removeObject:container];
}

- (void)audioRecentsChanged:(__unused NSNotification *)notification
{
    [self updateVisibleSections];
}

- (void)updateAudioRecentsContainer
{
    const BOOL shouldShowAudioRecentsContainer = [self recentAudioMediaPresent];
    const BOOL audioRecentsContainerPresent = self.audioRecentsView != nil;

    if (audioRecentsContainerPresent == shouldShowAudioRecentsContainer) {
        return;
    }
    if (shouldShowAudioRecentsContainer) {
        _audioRecentsView = [[VLCLibraryHomeViewAudioCarouselContainerView alloc] init];
        self.audioRecentsView.audioLibrarySegment = VLCAudioLibraryRecentsSegment;
        // Keep the canonical container order: the video recents row comes first.
        [_containers insertObject:self.audioRecentsView atIndex:1];
    } else {
        [self removeRecentItemsContainer:_audioRecentsView];
        _audioRecentsView = nil;
    }
}

- (nullable NSView<VLCLibraryHomeViewContainerView> *)containerViewForSection:(VLCLibraryHomeSectionType)section
{
    switch (section) {
        case VLCLibraryHomeSectionRecentlyWatched:
            return self.recentsView;
        case VLCLibraryHomeSectionRecentlyListened:
            return self.audioRecentsView;
        case VLCLibraryHomeSectionRecentlyAddedVideos:
            return self.recentlyAddedVideosView;
        case VLCLibraryHomeSectionRecentlyAddedMusic:
            return self.recentlyAddedAudioView;
        case VLCLibraryHomeSectionBrowse:
            return self.browseView;
        case VLCLibraryHomeSectionVideoLibrary:
            return [self containerViewForGroup:VLCMediaLibraryParentGroupTypeVideoLibrary];
    }
    return nil;
}

- (NSArray<NSView<VLCLibraryHomeViewContainerView> *> *)orderedEnabledContainers
{
    NSMutableArray<NSView<VLCLibraryHomeViewContainerView> *> * const containers = [NSMutableArray array];
    for (NSNumber * const section in VLCLibraryHomeSection.allSections) {
        if (![VLCLibraryHomeSection isSectionEnabled:section.unsignedIntegerValue]) {
            continue;
        }
        NSView<VLCLibraryHomeViewContainerView> * const container =
            [self containerViewForSection:section.unsignedIntegerValue];
        if (container != nil) {
            [containers addObject:container];
        }
    }
    return containers;
}

- (void)detachContainerView:(NSView<VLCLibraryHomeViewContainerView> *)container
{
    NSStackView * const stackView = self.collectionsStackView;
    if (stackView == nil) {
        return;
    }
    if (container.constraintsWithSuperview.count > 0) {
        [stackView removeConstraints:container.constraintsWithSuperview];
    }
    [stackView removeArrangedSubview:container];
    [container removeFromSuperview];
}

- (void)updateVisibleSections
{
    if (!NSThread.isMainThread) {
        __weak typeof(self) weakSelf = self;
        dispatch_async(dispatch_get_main_queue(), ^{
            [weakSelf updateVisibleSections];
        });
        return;
    }

    NSStackView * const stackView = self.collectionsStackView;
    if (stackView == nil) {
        return;
    }

    [self updateAudioRecentsContainer];
    NSArray<NSView<VLCLibraryHomeViewContainerView> *> * const desired = [self orderedEnabledContainers];

    // Detach containers whose section is disabled (or whose content vanished).
    for (NSView * const view in stackView.arrangedSubviews.copy) {
        if (view == self.customizationView || view == self.actionsView) {
            continue;
        }
        if (![desired containsObject:(NSView<VLCLibraryHomeViewContainerView> *)view]) {
            [self detachContainerView:(NSView<VLCLibraryHomeViewContainerView> *)view];
        }
    }

    // Attach the enabled containers in presentation order, after the chrome rows.
    NSUInteger index = [stackView.arrangedSubviews indexOfObject:self.actionsView] + 1;
    for (NSView<VLCLibraryHomeViewContainerView> * const container in desired) {
        if ([stackView.arrangedSubviews indexOfObject:container] == NSNotFound) {
            [stackView insertArrangedSubview:container atIndex:index];
            [self setupContainerView:container withStackView:stackView];
        }
        index = [stackView.arrangedSubviews indexOfObject:container] + 1;
    }
}

- (void)generateGenericCollectionViewContainers
{
    NSUInteger i = VLCMediaLibraryParentGroupTypeRecentVideos + 1;

    for (; i <= VLCMediaLibraryParentGroupTypeVideoLibrary; ++i) {
        VLCLibraryHomeViewVideoGridContainerView * const containerView = [[VLCLibraryHomeViewVideoGridContainerView alloc] init];
        containerView.videoGroup = i;
        [_containers addObject:containerView];
    }
}

- (void)reloadData
{
    dispatch_async(dispatch_get_main_queue(), ^{
        for (NSView<VLCLibraryHomeViewContainerView> * const containerView in self->_containers) {
            if ([containerView isKindOfClass:VLCLibraryHomeViewBaseCarouselContainerView.class]) {
                VLCLibraryHomeViewBaseCarouselContainerView * const baseContainerView = (VLCLibraryHomeViewBaseCarouselContainerView *)containerView;
                [baseContainerView reloadData];
            }
        }
    });
}

- (void)connectContainers
{
    for (NSView<VLCLibraryHomeViewContainerView> * const container in _containers) {
        [container connect];
    }
}

- (void)disconnectContainers
{
    for (NSView<VLCLibraryHomeViewContainerView> * const container in _containers) {
        [container disconnect];
    }
}

- (NSArray<NSLayoutConstraint*> *)setupViewConstraints:(NSView *)view
                                         withStackView:(NSStackView *)stackView
{
    if (view == nil || stackView == nil) {
        return @[];
    }

    view.translatesAutoresizingMaskIntoConstraints = NO;

    if (@available(macOS 26.0, *)) {
        if (![view isKindOfClass:VLCLibraryHomeViewBaseCarouselContainerView.class]) {
            NSArray<NSLayoutConstraint *> * const constraints = @[
                [view.leadingAnchor constraintEqualToAnchor:stackView.safeAreaLayoutGuide.leadingAnchor],
                [view.trailingAnchor constraintEqualToAnchor:stackView.safeAreaLayoutGuide.trailingAnchor],
            ];
            [NSLayoutConstraint activateConstraints:constraints];
            return constraints;
        }
    }

    NSArray<NSLayoutConstraint*> * const constraintsWithSuperview = @[
        [NSLayoutConstraint constraintWithItem:view
                                     attribute:NSLayoutAttributeLeft
                                     relatedBy:NSLayoutRelationEqual
                                        toItem:stackView
                                     attribute:NSLayoutAttributeLeft
                                    multiplier:1
                                      constant:0
        ],
        [NSLayoutConstraint constraintWithItem:view
                                     attribute:NSLayoutAttributeRight
                                     relatedBy:NSLayoutRelationEqual
                                        toItem:stackView
                                     attribute:NSLayoutAttributeRight
                                    multiplier:1
                                      constant:0
        ],
    ];
    [stackView addConstraints:constraintsWithSuperview];

    return constraintsWithSuperview;
}

- (void)setupContainerView:(NSView<VLCLibraryHomeViewContainerView> *)containerView
              withStackView:(NSStackView *)stackView
{
    if (containerView == nil || stackView == nil) {
        return;
    }

    containerView.constraintsWithSuperview = [self setupViewConstraints:containerView
                                                          withStackView:stackView];
}

- (void)addView:(NSView *)view
    toStackView:(NSStackView *)stackView
{
    if (view == nil || stackView == nil) {
        return;
    }

    [stackView addArrangedSubview:view];
    [self setupViewConstraints:view withStackView:stackView];
}

- (void)addContainerView:(NSView<VLCLibraryHomeViewContainerView> *)containerView
             toStackView:(NSStackView *)stackView
{
    if (containerView == nil || stackView == nil) {
        return;
    }

    [stackView addArrangedSubview:containerView];
    [self setupContainerView:containerView withStackView:stackView];
}

- (void)setCollectionsStackView:(NSStackView *)collectionsStackView
{
    NSParameterAssert(collectionsStackView);

    if (_collectionsStackView) {
        for (NSView<VLCLibraryHomeViewContainerView> * const containerView in _containers) {
            if (containerView.constraintsWithSuperview.count > 0) {
                [_collectionsStackView removeConstraints:containerView.constraintsWithSuperview];
            }
        }
    }

    _collectionsStackView = collectionsStackView;
    _collectionsStackView.spacing = VLCUIUnits.largeSpacing;
    _collectionsStackView.orientation = NSUserInterfaceLayoutOrientationVertical;
    _collectionsStackView.alignment = NSLayoutAttributeLeading;
    _collectionsStackView.distribution = NSStackViewDistributionFill;
    [_collectionsStackView setHuggingPriority:NSLayoutPriorityDefaultHigh
                               forOrientation:NSLayoutConstraintOrientationVertical];

    for (NSView * const view in _collectionsStackView.arrangedSubviews.copy) {
        [_collectionsStackView removeArrangedSubview:view];
        [view removeFromSuperview];
    }

    [self addView:self.customizationView toStackView:collectionsStackView];
    [self addView:self.actionsView toStackView:collectionsStackView];
    [self updateVisibleSections];
}

- (void)setCollectionViewItemSize:(NSSize)collectionViewItemSize
{
    _collectionViewItemSize = collectionViewItemSize;

     for (NSView<VLCLibraryHomeViewContainerView> *containerView in _containers) {
        if ([containerView isKindOfClass:VLCLibraryHomeViewVideoGridContainerView.class]) {
            VLCLibraryHomeViewVideoGridContainerView * const collectionViewContainerView = (VLCLibraryHomeViewVideoGridContainerView *)containerView;
            collectionViewContainerView.collectionViewDelegate.staticItemSize = collectionViewItemSize;
        }
    }
}

- (void)setCollectionViewSectionInset:(NSEdgeInsets)collectionViewSectionInset
{
    _collectionViewSectionInset = collectionViewSectionInset;

     for (NSView<VLCLibraryHomeViewContainerView> *containerView in _containers) {
        if ([containerView isKindOfClass:VLCLibraryHomeViewVideoGridContainerView.class]) {
            VLCLibraryHomeViewVideoGridContainerView * const collectionViewContainerView = (VLCLibraryHomeViewVideoGridContainerView *)containerView;
            collectionViewContainerView.collectionViewLayout.sectionInset = collectionViewSectionInset;
        }
     }
}

- (void)setCollectionViewMinimumLineSpacing:(CGFloat)collectionViewMinimumLineSpacing
{
    _collectionViewMinimumLineSpacing = collectionViewMinimumLineSpacing;

     for (NSView<VLCLibraryHomeViewContainerView> *containerView in _containers) {
        if ([containerView isKindOfClass:VLCLibraryHomeViewVideoGridContainerView.class]) {
            VLCLibraryHomeViewVideoGridContainerView * const collectionViewContainerView = (VLCLibraryHomeViewVideoGridContainerView *)containerView;
            collectionViewContainerView.collectionViewLayout.minimumLineSpacing = collectionViewMinimumLineSpacing;
        }
    }
}

- (void)setCollectionViewMinimumInteritemSpacing:(CGFloat)collectionViewMinimumInteritemSpacing
{
    _collectionViewMinimumInteritemSpacing = collectionViewMinimumInteritemSpacing;

    for (NSView<VLCLibraryHomeViewContainerView> * const containerView in _containers) {
        if ([containerView isKindOfClass:VLCLibraryHomeViewVideoGridContainerView.class]) {
            VLCLibraryHomeViewVideoGridContainerView * const collectionViewContainerView = (VLCLibraryHomeViewVideoGridContainerView *)containerView;
            collectionViewContainerView.collectionViewLayout.minimumInteritemSpacing = collectionViewMinimumInteritemSpacing;
        }
    }
}


- (NSView<VLCLibraryHomeViewContainerView> *)containerViewForGroup:(VLCMediaLibraryParentGroupType)group
{
    const NSUInteger index = [_containers indexOfObjectPassingTest:^BOOL(NSView<VLCLibraryHomeViewContainerView> * const container, const NSUInteger __unused idx, BOOL * const __unused stop) {
        if ([container conformsToProtocol:@protocol(VLCLibraryHomeViewVideoContainerView)]) {
            NSView<VLCLibraryHomeViewVideoContainerView> * const videoContainer = (NSView<VLCLibraryHomeViewVideoContainerView> *)container;
            return videoContainer.videoGroup == group;
        }
        return NO;
    }];

    if (index == NSNotFound) {
        return nil;
    }

    return [_containers objectAtIndex:index];
}

- (void)presentLibraryItem:(id<VLCMediaLibraryItemProtocol>)libraryItem
{
    if (libraryItem == nil) {
        return;
    }

    // TODO: Make this work agnostically of video type
    NSView<VLCLibraryHomeViewVideoContainerView, VLCLibraryItemPresentingCapable> * const containerView =
        (NSView<VLCLibraryHomeViewVideoContainerView, VLCLibraryItemPresentingCapable> *)[self containerViewForGroup:VLCMediaLibraryParentGroupTypeVideoLibrary];
    if (containerView == nil) {
        return;
    }

    // If the video library section is hidden on Home, fall back to the full
    // video library segment so the item is still presented somewhere visible.
    if (![self.collectionsStackView.arrangedSubviews containsObject:containerView]) {
        [VLCMain.sharedInstance.libraryWindow.splitViewController.navSidebarViewController
            selectSegment:VLCLibraryVideoSegmentType];
        return;
    }

    [containerView presentLibraryItem:libraryItem];
}

@end
