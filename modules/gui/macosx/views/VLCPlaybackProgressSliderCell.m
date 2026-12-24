/*****************************************************************************
 * VLCPlaybackProgressSliderCell.m
 *****************************************************************************
 * Copyright (C) 2017 VLC authors and VideoLAN
 *
 * Authors: Marvin Scholz <epirat07 at gmail dot com>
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

#import "VLCPlaybackProgressSliderCell.h"

#import <CoreVideo/CoreVideo.h>

#import "extensions/NSColor+VLCAdditions.h"

#import "main/CompatibilityFixes.h"
#import "main/VLCMain.h"

#import "playqueue/VLCPlayerController.h"
#import "playqueue/VLCPlayQueueController.h"

#import "library/VLCInputItem.h"

#import <vlc_input_item.h>

#import "views/VLCUIUnits.h"

@interface VLCPlaybackProgressSliderCell ()
{
    NSInteger _animationWidth;
    NSInteger _animationPosition;
    double _lastTime;
    double _deltaToLastFrame;
    CVDisplayLinkRef _displayLink;

    NSColor *_emptySliderBackgroundColor;

    enum vlc_player_abloop _abLoopState;
    CGFloat _aToBLoopAMarkPosition; // Position of the A loop mark as a fraction of slider width
    CGFloat _aToBLoopBMarkPosition; // Position of the B loop mark as a fraction of slider width

    NSArray<NSValue *> *_downloadedRanges; // Normalized [start,end] downloaded piece ranges
    NSString *_lastMapString;              // Last parsed piece-map string
    input_item_t *_mapItem;                // Input item the current map belongs to
    CFAbsoluteTime _lastMapPoll;           // Throttle for map polling
    NSTimer *_mapTimer;                    // Periodic map refresh (paused/buffering)
}

- (void)displayLink:(CVDisplayLinkRef)displayLink tickWithTime:(const CVTimeStamp *)inNow;
- (void)refreshDownloadMap;
- (nullable NSArray<NSValue *> *)parseMapString:(NSString *)mapString;

@end

static CVReturn DisplayLinkCallback(CVDisplayLinkRef displayLink,
                                    const CVTimeStamp *inNow,
                                    const CVTimeStamp *__unused inOutputTime,
                                    CVOptionFlags __unused flagsIn,
                                    CVOptionFlags *__unused flagsOut,
                                    void *displayLinkContext)
{
    const CVTimeStamp inNowCopy = *inNow;
    dispatch_async(dispatch_get_main_queue(), ^{
        VLCPlaybackProgressSliderCell * const sliderCell = (__bridge VLCPlaybackProgressSliderCell*)displayLinkContext;
        [sliderCell displayLink:displayLink tickWithTime:&inNowCopy];
    });
    return kCVReturnSuccess;
}

@implementation VLCPlaybackProgressSliderCell

- (instancetype)initWithCoder:(NSCoder *)coder
{
    self = [super initWithCoder:coder];
    if (self) {
        _animationWidth = self.controlView.bounds.size.width;

        [self setSliderStyleLight];
        [self updateAtoBLoopState];
        [self initDisplayLink];

        NSNotificationCenter * const notificationCenter = NSNotificationCenter.defaultCenter;
        [notificationCenter addObserver:self
                               selector:@selector(abLoopStateChanged:)
                                   name:VLCPlayerABLoopStateChanged
                                 object:nil];

        // Refresh the torrent download map even while paused or buffering,
        // when the slider is not otherwise being redrawn.
        __weak typeof(self) weakSelf = self;
        _mapTimer = [NSTimer scheduledTimerWithTimeInterval:0.5
                                                    repeats:YES
                                                      block:^(NSTimer *timer) {
            (void)timer;
            [weakSelf refreshDownloadMap];
        }];
    }
    return self;
}

- (void)dealloc
{
    [_mapTimer invalidate];
    if (_mapItem != NULL)
        input_item_Release(_mapItem);
    CVDisplayLinkRelease(_displayLink);
}

- (void)initDisplayLink
{
    const CVReturn ret = CVDisplayLinkCreateWithActiveCGDisplays(&_displayLink);
    NSAssert(ret == kCVReturnSuccess && _displayLink != NULL, @"Could not init displaylink");
    CVDisplayLinkSetOutputCallback(_displayLink, DisplayLinkCallback, (__bridge void*) self);
}

- (void)setSliderStyleLight
{
    _emptySliderBackgroundColor = NSColor.VLCSliderLightBackgroundColor;
}

- (void)setSliderStyleDark
{
    _emptySliderBackgroundColor = NSColor.VLCSliderDarkBackgroundColor;
}

- (void)abLoopStateChanged:(NSNotification *)notification
{
    [self updateAtoBLoopState];
}

- (void)updateAtoBLoopState
{
    VLCPlayerController * const playerController =
        VLCMain.sharedInstance.playQueueController.playerController;

    _abLoopState = playerController.abLoopState;
    _aToBLoopAMarkPosition = playerController.aLoopPosition;
    _aToBLoopBMarkPosition = playerController.bLoopPosition;
}

- (void)displayLink:(CVDisplayLinkRef)displayLink tickWithTime:(const CVTimeStamp *)inNow
{
    if (_lastTime == 0) {
        _deltaToLastFrame = 0;
    } else {
        _deltaToLastFrame = (double)(inNow->videoTime - _lastTime) / inNow->videoTimeScale;
    }
    _lastTime = inNow->videoTime;

    self.controlView.needsDisplay = YES;
}

#pragma mark -
#pragma mark Normal slider drawing

- (void)drawKnob:(NSRect)knobRect
{
    if (self.knobHidden) {
        return;
    }

    [super drawKnob:knobRect];
}

- (void)drawBarInside:(NSRect)rect flipped:(BOOL)flipped
{
    static const CGFloat trackBorderRadius = 1;

    [self refreshDownloadMap];

    // Empty Track Drawing
    NSBezierPath * const emptyTrackPath =
        [NSBezierPath bezierPathWithRoundedRect:rect
                                        xRadius:trackBorderRadius
                                        yRadius:trackBorderRadius];
    [_emptySliderBackgroundColor setFill];
    [emptyTrackPath fill];

    // Downloaded-but-unplayed ranges (torrent streaming availability), drawn
    // as a faint accent tint so the user can see which parts can be seeked to
    // and played instantly.
    if (_downloadedRanges.count > 0) {
        [NSGraphicsContext saveGraphicsState];
        [emptyTrackPath addClip];
        [[NSColor.VLCAccentColor colorWithAlphaComponent:0.30] setFill];
        for (NSValue *range in _downloadedRanges) {
            const CGPoint p = range.pointValue;
            const NSRect rangeRect =
                NSMakeRect(rect.origin.x + p.x * rect.size.width,
                           rect.origin.y,
                           (p.y - p.x) * rect.size.width,
                           rect.size.height);
            NSRectFill(rangeRect);
        }
        [NSGraphicsContext restoreGraphicsState];
    }

    if (self.knobHidden) {
        return;
    }

    // Calculate filled track
    NSRect filledTrackRect = rect;
    const NSRect knobRect = [self knobRectFlipped:NO];
    filledTrackRect.size.width = knobRect.origin.x + (knobRect.size.width / 2);

    // Filled Track Drawing
    NSBezierPath * const filledTrackPath = 
        [NSBezierPath bezierPathWithRoundedRect:filledTrackRect
                                        xRadius:trackBorderRadius
                                        yRadius:trackBorderRadius];

    [NSColor.VLCAccentColor setFill];
    [filledTrackPath fill];
}

#pragma mark -
#pragma mark Torrent download map

- (void)refreshDownloadMap
{
    const CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    if (now - _lastMapPoll < 0.4) {
        return;
    }
    _lastMapPoll = now;

    VLCPlayerController * const playerController =
        VLCMain.sharedInstance.playQueueController.playerController;
    input_item_t * const item = playerController.currentMedia.vlcInputItem;

    if (item != _mapItem) {
        /* Hold a reference so the pointer cannot dangle (and be reused by a
         * different item) between polls, which would show a stale map. */
        if (_mapItem != NULL)
            input_item_Release(_mapItem);
        _mapItem = item != NULL ? input_item_Hold(item) : NULL;
        _lastMapString = nil;
        if (_downloadedRanges.count > 0) {
            _downloadedRanges = nil;
            self.controlView.needsDisplay = YES;
        }
    }
    if (item == NULL) {
        return;
    }

    char * const value = input_item_GetInfo(item, ".torrent", "map");
    if (value == NULL) {
        return;
    }
    NSString * const mapString = [NSString stringWithUTF8String:value];
    free(value);

    // An empty value can mean the category is mid-update: keep the last map.
    if (mapString.length == 0) {
        return;
    }
    if (_lastMapString != nil && [mapString isEqualToString:_lastMapString]) {
        return;
    }
    _lastMapString = mapString;
    _downloadedRanges = [self parseMapString:mapString];
    self.controlView.needsDisplay = YES;
}

- (nullable NSArray<NSValue *> *)parseMapString:(NSString *)mapString
{
    // Format: "<total>;<a>-<b>,<c>,<d>-<e>" (piece indices relative to file).
    NSArray<NSString *> * const parts = [mapString componentsSeparatedByString:@";"];
    if (parts.count != 2) {
        return nil;
    }
    const NSInteger total = parts[0].integerValue;
    if (total <= 0) {
        return nil;
    }

    NSMutableArray<NSValue *> * const ranges = [NSMutableArray array];
    for (NSString *range in [parts[1] componentsSeparatedByString:@","]) {
        if (range.length == 0) {
            continue;
        }
        NSArray<NSString *> * const bounds = [range componentsSeparatedByString:@"-"];
        const NSInteger a = bounds[0].integerValue;
        const NSInteger b = bounds.count > 1 ? bounds[1].integerValue : a;
        const CGFloat start = (CGFloat)a / (CGFloat)total;
        const CGFloat end = (CGFloat)(b + 1) / (CGFloat)total;
        if (end > start) {
            [ranges addObject:[NSValue valueWithPoint:NSMakePoint(start, end)]];
        }
    }
    return ranges;
}

#pragma mark -
#pragma mark Indefinite slider drawing

- (void)drawAnimationInRect:(NSRect)rect
{
    [NSGraphicsContext saveGraphicsState];
    rect = NSInsetRect(rect, 1.0, 1.0);
    NSBezierPath * const fullPath =
        [NSBezierPath bezierPathWithRoundedRect:rect xRadius:2.0 yRadius:2.0];
    [fullPath setClip];

    // Use previously calculated position
    rect.origin.x = _animationPosition;

    // Calculate new position for next Frame
    if (_animationPosition < (rect.size.width + _animationWidth)) {
        _animationPosition += (rect.size.width + _animationWidth) * _deltaToLastFrame;
    } else {
        _animationPosition = -(_animationWidth);
    }

    rect.size.width = _animationWidth;

    [NSGraphicsContext restoreGraphicsState];
    _deltaToLastFrame = 0;
}

- (void)drawCustomTickMarkAtPosition:(const CGFloat)position 
                         inCellFrame:(const NSRect)cellFrame
                           withColor:(NSColor * const)color
{
    const CGFloat tickThickness = VLCUIUnits.sliderTickThickness;
    const CGSize cellSize = cellFrame.size;
    NSRect tickFrame;

    if (self.isVertical) {
        const CGFloat tickY = cellSize.height * position;
        tickFrame = NSMakeRect(cellFrame.origin.x, tickY, cellSize.width, tickThickness);
    } else {
        const CGFloat tickX = cellSize.width * position;
        tickFrame = NSMakeRect(tickX, cellFrame.origin.y, tickThickness, cellSize.height);
    }

    const NSAlignmentOptions alignOpts =
        NSAlignMinXOutward | NSAlignMinYOutward | NSAlignWidthOutward | NSAlignMaxYOutward;
    const NSRect finalTickRect =
        [self.controlView backingAlignedRect:tickFrame options:alignOpts];

    [color setFill];
    NSRectFill(finalTickRect);
}

- (void)drawWithFrame:(NSRect)cellFrame inView:(NSView *)controlView
{
    if (self.indefinite) {
        return [self drawAnimationInRect:cellFrame];
    } else {
        [super drawWithFrame:cellFrame inView:controlView];
    }

    if (_abLoopState == VLC_PLAYER_ABLOOP_NONE) {
        return;
    }

    if (_aToBLoopAMarkPosition >= 0) {
        [self drawCustomTickMarkAtPosition:_aToBLoopAMarkPosition
                               inCellFrame:cellFrame
                                 withColor:_emptySliderBackgroundColor];
    }
    if (_aToBLoopBMarkPosition >= 0) {
        [self drawCustomTickMarkAtPosition:_aToBLoopBMarkPosition
                               inCellFrame:cellFrame
                                 withColor:_emptySliderBackgroundColor];
    }

    // Redraw knob
    [super drawKnob];
}

#pragma mark -
#pragma mark Animation handling

- (void)beginAnimating
{
    const CVReturn err = CVDisplayLinkStart(_displayLink);
    NSAssert(err == kCVReturnSuccess, @"Display link animation start should not return error!");
    _animationPosition = -(_animationWidth);
    self.enabled = NO;
}

- (void)endAnimating
{
    CVDisplayLinkStop(_displayLink);
    self.enabled = YES;

}

- (void)setIndefinite:(BOOL)indefinite
{
    if (self.indefinite == indefinite) {
        return;
    }

    _indefinite = indefinite;

    if (indefinite) {
        [self beginAnimating];
    } else {
        [self endAnimating];
    }
}

- (void)setKnobHidden:(BOOL)knobHidden
{
    _knobHidden = knobHidden;
    self.controlView.needsDisplay = YES;
}


@end
