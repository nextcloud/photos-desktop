// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Poster frames on the Mac: AVAssetImageGenerator (as the Apple app). A remote video is an AVURLAsset with an own URL
// scheme whose AVAssetResourceLoader delegate only queues AVFoundation's loading requests; they are answered on the
// calling worker thread with byte ranges from the RangeReader (the app's HttpClient), newest request first, one chunk
// at a time, so AVFoundation never waits behind a long read it no longer needs.
// Ported in spirit from photos-apple: PhotosMedia/DevicePreviews.swift, StreamingAssetLoader.swift.

#include "media/VideoPoster.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>

#include <cmath>

using namespace Qt::StringLiterals;

@interface NCPPosterLoader : NSObject <AVAssetResourceLoaderDelegate>
@property(nonatomic, strong) NSCondition *condition;
@property(nonatomic, strong) NSMutableArray<AVAssetResourceLoadingRequest *> *pending;
@end

@implementation NCPPosterLoader
- (instancetype)init
{
    if ((self = [super init])) {
        _condition = [[NSCondition alloc] init];
        _pending = [NSMutableArray array];
    }
    return self;
}

- (BOOL)resourceLoader:(AVAssetResourceLoader *)resourceLoader
    shouldWaitForLoadingOfRequestedResource:(AVAssetResourceLoadingRequest *)loadingRequest
{
    (void)resourceLoader;
    [_condition lock];
    [_pending addObject:loadingRequest];
    [_condition signal];
    [_condition unlock];
    return YES;
}

- (void)resourceLoader:(AVAssetResourceLoader *)resourceLoader didCancelLoadingRequest:(AVAssetResourceLoadingRequest *)loadingRequest
{
    (void)resourceLoader;
    [_condition lock];
    [_pending removeObject:loadingRequest];
    [_condition signal];
    [_condition unlock];
}
@end

namespace ncp::media::VideoPoster {

namespace {

QImage imageFrom(CGImageRef cgImage)
{
    if (!cgImage)
        return {};
    const size_t width = CGImageGetWidth(cgImage);
    const size_t height = CGImageGetHeight(cgImage);
    QImage image(int(width), int(height), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(image.bits(), width, height, 8, size_t(image.bytesPerLine()), space,
                                                 uint32_t(kCGImageAlphaPremultipliedFirst) | uint32_t(kCGBitmapByteOrder32Little));
    CGColorSpaceRelease(space);
    if (!context)
        return {};
    CGContextDrawImage(context, CGRectMake(0, 0, CGFloat(width), CGFloat(height)), cgImage);
    CGContextRelease(context);
    return image.convertToFormat(QImage::Format_RGB32);
}

NSString *contentType(const QString &name)
{
    const QString suffix = QFileInfo(name).suffix().toLower();
    if (suffix == u"mov" || suffix == u"qt")
        return AVFileTypeQuickTimeMovie;
    if (suffix == u"m4v")
        return AVFileTypeAppleM4V;
    if (suffix == u"3gp")
        return AVFileType3GPP;
    if (UTType *type = [UTType typeWithFilenameExtension:suffix.toNSString()])
        return type.identifier;
    return AVFileTypeMPEG4;
}

/// One poster: the asset, its generator and (for a remote file) the requests to answer.
class MacPoster
{
public:
    MacPoster(AVURLAsset *asset, NCPPosterLoader *loader, RangeReader *reader, const QString &name, int maxPixels,
              net::CancelTokenPtr cancel)
        : m_asset(asset)
        , m_loader(loader ? loader : [[NCPPosterLoader alloc] init])
        , m_reader(reader)
        , m_type(contentType(name))
        , m_cancel(std::move(cancel))
    {
        m_generator = [AVAssetImageGenerator assetImageGeneratorWithAsset:asset];
        m_generator.appliesPreferredTrackTransform = YES;
        m_generator.maximumSize = CGSizeMake(maxPixels, maxPixels);
        m_generator.requestedTimeToleranceBefore = kCMTimeZero;
        m_generator.requestedTimeToleranceAfter = CMTimeMakeWithSeconds(2, 600);
        m_clock.start();
    }

    bool expired() const
    {
        return (m_cancel && m_cancel->isCancelled()) || m_clock.hasExpired(timeoutMs) ||
               (m_reader && m_reader->failure() != Failure::None);
    }

    double duration()
    {
        __block double seconds = -1;
        __block bool done = false;
        NCPPosterLoader *loader = m_loader;
        AVURLAsset *asset = m_asset; // the handler may come after a give-up: never through `this`
        [asset loadValuesAsynchronouslyForKeys:@[ @"duration" ]
                               completionHandler:^{
                                   NSError *error = nil;
                                   if ([asset statusOfValueForKey:@"duration" error:&error] == AVKeyValueStatusLoaded) {
                                       const CMTime duration = asset.duration;
                                       if (CMTIME_IS_NUMERIC(duration))
                                           seconds = CMTimeGetSeconds(duration);
                                   }
                                   [loader.condition lock];
                                   done = true;
                                   [loader.condition signal];
                                   [loader.condition unlock];
                               }];
        if (!serveUntil(^bool { return done; }))
            [m_asset cancelLoading];
        return seconds;
    }

    QImage frameAt(double time)
    {
        __block QImage image;
        __block bool done = false;
        NCPPosterLoader *loader = m_loader;
        NSValue *at = [NSValue valueWithCMTime:CMTimeMakeWithSeconds(std::max(0.0, time), 600)];
        [m_generator generateCGImagesAsynchronouslyForTimes:@[ at ]
                                          completionHandler:^(CMTime, CGImageRef cgImage, CMTime, AVAssetImageGeneratorResult result,
                                                              NSError *) {
                                              if (result == AVAssetImageGeneratorSucceeded)
                                                  image = imageFrom(cgImage);
                                              [loader.condition lock];
                                              done = true;
                                              [loader.condition signal];
                                              [loader.condition unlock];
                                          }];
        // A give-up cancels the generation; the handler then writes only into the block's own storage.
        if (!serveUntil(^bool { return done; }))
            [m_generator cancelAllCGImageGeneration];
        [loader.condition lock];
        const QImage copy = done ? image : QImage();
        [loader.condition unlock];
        return copy;
    }

    void stop()
    {
        [m_generator cancelAllCGImageGeneration];
        [m_asset cancelLoading];
        failPending();
    }

private:
    /// Answers loading requests until `finished` is true; false when it gave up (timeout, cancelled, read stopped).
    bool serveUntil(bool (^finished)())
    {
        NSCondition *condition = m_loader.condition;
        [condition lock];
        while (!finished()) {
            if (expired()) {
                [condition unlock];
                failPending();
                return false;
            }
            AVAssetResourceLoadingRequest *request = nil;
            for (AVAssetResourceLoadingRequest *candidate in [m_loader.pending reverseObjectEnumerator]) {
                if (!candidate.isCancelled && !candidate.isFinished) {
                    request = candidate;
                    break;
                }
            }
            [m_loader.pending filterUsingPredicate:[NSPredicate predicateWithBlock:^BOOL(AVAssetResourceLoadingRequest *r, NSDictionary *) {
                                  return !r.isCancelled && !r.isFinished;
                              }]];
            if (!request || !m_reader) {
                [condition waitUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.2]];
                continue;
            }
            [condition unlock];
            serveChunk(request);
            [condition lock];
        }
        [condition unlock];
        return true;
    }

    void finish(AVAssetResourceLoadingRequest *request, bool ok)
    {
        if (ok)
            [request finishLoading];
        else
            [request finishLoadingWithError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorCannotLoadFromNetwork userInfo:nil]];
        [m_loader.condition lock];
        [m_loader.pending removeObject:request];
        [m_loader.condition unlock];
    }

    void failPending()
    {
        [m_loader.condition lock];
        NSArray<AVAssetResourceLoadingRequest *> *open = [m_loader.pending copy];
        [m_loader.pending removeAllObjects];
        [m_loader.condition unlock];
        for (AVAssetResourceLoadingRequest *request in open) {
            if (!request.isCancelled && !request.isFinished)
                [request finishLoadingWithError:[NSError errorWithDomain:NSURLErrorDomain code:NSURLErrorCancelled userInfo:nil]];
        }
    }

    /// One step of a request: its content information, then one chunk of its data.
    void serveChunk(AVAssetResourceLoadingRequest *request)
    {
        const qint64 size = m_reader->size();
        if (size < 0) {
            finish(request, false);
            return;
        }
        if (AVAssetResourceLoadingContentInformationRequest *info = request.contentInformationRequest) {
            info.contentType = m_type;
            info.contentLength = size;
            info.byteRangeAccessSupported = YES;
        }
        AVAssetResourceLoadingDataRequest *data = request.dataRequest;
        if (!data) {
            finish(request, true);
            return;
        }
        const qint64 start = data.currentOffset;
        const qint64 end = data.requestsAllDataToEndOfResource ? size : std::min<qint64>(size, data.requestedOffset + data.requestedLength);
        if (start >= end) {
            finish(request, true);
            return;
        }
        const QByteArray bytes = m_reader->read(start, std::min<qint64>(chunkBytes, end - start));
        if (bytes.isEmpty()) {
            finish(request, false);
            return;
        }
        [data respondWithData:[NSData dataWithBytes:bytes.constData() length:NSUInteger(bytes.size())]];
        if (start + bytes.size() >= end)
            finish(request, true);
    }

    AVURLAsset *m_asset;
    NCPPosterLoader *m_loader;
    AVAssetImageGenerator *m_generator;
    RangeReader *m_reader;
    NSString *m_type;
    net::CancelTokenPtr m_cancel;
    QElapsedTimer m_clock;
};

Result run(MacPoster &poster)
{
    Result result;
    const double duration = poster.duration();
    result.image = pick(candidateTimes(duration), [&](double time) { return poster.frameAt(time); },
                        [&] { return poster.expired(); });
    if (result.image.isNull()) {
        result.failure = poster.expired() ? Failure::Network : Failure::Unreadable;
        result.detail = duration < 0 ? u"the video could not be opened"_s : u"no frame"_s;
    }
    poster.stop();
    return result;
}

} // namespace

Result fromFile(const QString &path, int maxPixels, const net::CancelTokenPtr &cancel)
{
    if (!QFileInfo::exists(path))
        return {{}, Failure::Unreadable, u"no file"_s, 0};
    @autoreleasepool {
        AVURLAsset *asset = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:path.toNSString()] options:nil];
        MacPoster poster(asset, nil, nullptr, path, maxPixels, cancel);
        Result result = run(poster);
        if (result.failure == Failure::Network && !(cancel && cancel->isCancelled()))
            result.failure = Failure::Unreadable; // a local file does not get better by waiting
        return result;
    }
}

Result fromRemote(RangeReader &reader, const QString &name, int maxPixels)
{
    if (reader.size() < 0)
        return {{}, reader.failure(), reader.error(), reader.fetched()};
    @autoreleasepool {
        // An own scheme makes AVFoundation ask the delegate for every byte; the path keeps the name (and its suffix).
        NSURLComponents *components = [[NSURLComponents alloc] init];
        components.scheme = @"ncp-poster";
        components.host = @"video";
        components.path = [@"/" stringByAppendingString:QFileInfo(name).fileName().toNSString()];
        AVURLAsset *asset = [AVURLAsset URLAssetWithURL:components.URL options:nil];
        NCPPosterLoader *loader = [[NCPPosterLoader alloc] init];
        dispatch_queue_t queue = dispatch_queue_create("ncp.poster.loader", DISPATCH_QUEUE_SERIAL);
        [asset.resourceLoader setDelegate:loader queue:queue];
        MacPoster poster(asset, loader, &reader, name, maxPixels, reader.cancelToken());
        Result result = run(poster);
        if (result.image.isNull() && reader.failure() != Failure::None) {
            result.failure = reader.failure();
            result.detail = reader.error();
        }
        result.bytesRead = reader.fetched();
        return result;
    }
}

} // namespace ncp::media::VideoPoster
