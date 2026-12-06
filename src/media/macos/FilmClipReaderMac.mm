// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "media/FilmClipReader.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

#include <QTransform>

#include <cmath>

namespace ncp::media::FilmClipReader {

namespace {

void setError(QString *error, const QString &text)
{
    if (error)
        *error = text;
}

/// The track's display rotation (0, 90, 180, 270 degrees clockwise) from its preferred transform.
int rotationOf(CGAffineTransform transform)
{
    const double degrees = std::atan2(transform.b, transform.a) * 180.0 / M_PI;
    const int quarter = int(std::lround(degrees / 90.0));
    return ((quarter % 4) + 4) % 4 * 90;
}

QImage imageFrom(CVPixelBufferRef buffer)
{
    if (CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess)
        return {};
    const auto *base = static_cast<const uchar *>(CVPixelBufferGetBaseAddress(buffer));
    const int width = int(CVPixelBufferGetWidth(buffer));
    const int height = int(CVPixelBufferGetHeight(buffer));
    const auto stride = qsizetype(CVPixelBufferGetBytesPerRow(buffer));
    // 32BGRA in memory is QImage's ARGB32 on little-endian machines (every Mac Qt runs on).
    QImage image = base ? QImage(base, width, height, stride, QImage::Format_ARGB32).copy() : QImage();
    CVPixelBufferUnlockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
    return image;
}

} // namespace

bool read(const QString &path, double seconds, QSize limit, const std::function<bool(double, const QImage &)> &frame,
          QString *error)
{
    @autoreleasepool {
        AVURLAsset *asset = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:path.toNSString()] options:nil];
        __block NSArray<AVAssetTrack *> *tracks = nil;
        __block NSError *loadError = nil;
        dispatch_semaphore_t loaded = dispatch_semaphore_create(0);
        [asset loadTracksWithMediaType:AVMediaTypeVideo
                     completionHandler:^(NSArray<AVAssetTrack *> *result, NSError *failure) {
                       tracks = result;
                       loadError = failure;
                       dispatch_semaphore_signal(loaded);
                     }];
        dispatch_semaphore_wait(loaded, dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC));
        if (tracks.count == 0) {
            setError(error, loadError ? QString::fromNSString(loadError.localizedDescription)
                                      : QStringLiteral("No video track"));
            return false;
        }
        AVAssetTrack *track = tracks.firstObject;
        NSError *failure = nil;
        AVAssetReader *reader = [[AVAssetReader alloc] initWithAsset:asset error:&failure];
        if (!reader) {
            setError(error, QString::fromNSString(failure.localizedDescription));
            return false;
        }
        if (seconds > 0)
            reader.timeRange = CMTimeRangeMake(kCMTimeZero, CMTimeMakeWithSeconds(seconds, 600));
        NSDictionary *settings = @{(id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)};
        AVAssetReaderTrackOutput *output = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track
                                                                                      outputSettings:settings];
        output.alwaysCopiesSampleData = NO;
        if (![reader canAddOutput:output]) {
            setError(error, QStringLiteral("The video cannot be decoded"));
            return false;
        }
        [reader addOutput:output];
        if (![reader startReading]) {
            setError(error, reader.error ? QString::fromNSString(reader.error.localizedDescription)
                                         : QStringLiteral("The video cannot be read"));
            return false;
        }
        const int rotation = rotationOf(track.preferredTransform);
        bool any = false;
        while (true) {
            @autoreleasepool {
                CMSampleBufferRef sample = [output copyNextSampleBuffer];
                if (!sample)
                    break;
                const double time = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sample));
                QImage image;
                if (CVImageBufferRef buffer = CMSampleBufferGetImageBuffer(sample))
                    image = imageFrom(buffer);
                CFRelease(sample);
                if (image.isNull())
                    continue;
                if (rotation != 0)
                    image = image.transformed(QTransform().rotate(rotation));
                if (limit.isValid() && !limit.isEmpty() &&
                    (image.width() > limit.width() || image.height() > limit.height()))
                    image = image.scaled(limit, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                any = true;
                if (!frame(std::isfinite(time) ? std::max(0.0, time) : 0.0, image)) {
                    [reader cancelReading];
                    return true;
                }
            }
        }
        if (reader.status == AVAssetReaderStatusFailed) {
            setError(error, QString::fromNSString(reader.error.localizedDescription));
            return any;
        }
        if (!any)
            setError(error, QStringLiteral("The video has no frames"));
        return any;
    }
}

} // namespace ncp::media::FilmClipReader
