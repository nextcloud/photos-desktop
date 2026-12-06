// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "media/FilmAssetWriter.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>

#include <QFile>
#include <QThread>

#include <cstring>

namespace ncp::media {

struct FilmAssetWriter::Private
{
    AVAssetWriter *writer = nil;
    AVAssetWriterInput *video = nil;
    AVAssetWriterInput *audio = nil;
    AVAssetWriterInputPixelBufferAdaptor *adaptor = nil;
    CMAudioFormatDescriptionRef audioFormat = nullptr;
    QString path;
    int frameRate = 30;
    int audioRate = 0;
    QSize size;
    bool videoFinished = false;
    bool audioFinished = false;
};

FilmAssetWriter::FilmAssetWriter() : d(new Private) {}

FilmAssetWriter::~FilmAssetWriter()
{
    if (d->audioFormat)
        CFRelease(d->audioFormat);
    delete d;
}

bool FilmAssetWriter::open(const QString &path, QSize size, int frameRate, bool hevc, int audioRate, QString *error)
{
    @autoreleasepool {
        d->path = path;
        d->size = size;
        d->frameRate = frameRate;
        d->audioRate = audioRate;
        QFile::remove(path);
        NSError *failure = nil;
        d->writer = [[AVAssetWriter alloc] initWithURL:[NSURL fileURLWithPath:path.toNSString()]
                                              fileType:AVFileTypeMPEG4
                                                 error:&failure];
        if (!d->writer) {
            if (error)
                *error = QString::fromNSString(failure.localizedDescription);
            return false;
        }
        const double pixels = double(size.width()) * size.height();
        NSDictionary *compression = @{
            AVVideoAverageBitRateKey : @(int(pixels * frameRate * (hevc ? 0.09 : 0.14))),
            AVVideoExpectedSourceFrameRateKey : @(frameRate),
            AVVideoMaxKeyFrameIntervalKey : @(frameRate * 2),
        };
        NSDictionary *settings = @{
            AVVideoCodecKey : hevc ? AVVideoCodecTypeHEVC : AVVideoCodecTypeH264,
            AVVideoWidthKey : @(size.width()),
            AVVideoHeightKey : @(size.height()),
            AVVideoCompressionPropertiesKey : compression,
            AVVideoColorPropertiesKey : @{
                AVVideoColorPrimariesKey : AVVideoColorPrimaries_ITU_R_709_2,
                AVVideoTransferFunctionKey : AVVideoTransferFunction_ITU_R_709_2,
                AVVideoYCbCrMatrixKey : AVVideoYCbCrMatrix_ITU_R_709_2,
            },
        };
        d->video = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
        d->video.expectsMediaDataInRealTime = NO;
        d->adaptor = [AVAssetWriterInputPixelBufferAdaptor
            assetWriterInputPixelBufferAdaptorWithAssetWriterInput:d->video
                                       sourcePixelBufferAttributes:@{
                                           (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
                                           (id)kCVPixelBufferWidthKey : @(size.width()),
                                           (id)kCVPixelBufferHeightKey : @(size.height()),
                                       }];
        if (![d->writer canAddInput:d->video]) {
            if (error)
                *error = QStringLiteral("The video encoder is not available.");
            return false;
        }
        [d->writer addInput:d->video];
        if (audioRate > 0) {
            AudioChannelLayout layout = {};
            layout.mChannelLayoutTag = kAudioChannelLayoutTag_Stereo;
            d->audio = [AVAssetWriterInput
                assetWriterInputWithMediaType:AVMediaTypeAudio
                               outputSettings:@{
                                   AVFormatIDKey : @(kAudioFormatMPEG4AAC),
                                   AVSampleRateKey : @(audioRate),
                                   AVNumberOfChannelsKey : @2,
                                   AVEncoderBitRateKey : @192000,
                                   AVChannelLayoutKey : [NSData dataWithBytes:&layout length:sizeof(layout)],
                               }];
            d->audio.expectsMediaDataInRealTime = NO;
            if ([d->writer canAddInput:d->audio])
                [d->writer addInput:d->audio];
            else
                d->audio = nil;
            AudioStreamBasicDescription pcm = {};
            pcm.mSampleRate = audioRate;
            pcm.mFormatID = kAudioFormatLinearPCM;
            pcm.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
            pcm.mBytesPerPacket = 4;
            pcm.mFramesPerPacket = 1;
            pcm.mBytesPerFrame = 4;
            pcm.mChannelsPerFrame = 2;
            pcm.mBitsPerChannel = 16;
            CMAudioFormatDescriptionCreate(kCFAllocatorDefault, &pcm, sizeof(layout), &layout, 0, nullptr, nullptr,
                                           &d->audioFormat);
        }
        if (![d->writer startWriting]) {
            if (error)
                *error = QString::fromNSString(d->writer.error.localizedDescription);
            return false;
        }
        [d->writer startSessionAtSourceTime:kCMTimeZero];
        return true;
    }
}

bool FilmAssetWriter::readyForVideo() const
{
    return d->video && d->video.readyForMoreMediaData;
}

bool FilmAssetWriter::readyForAudio() const
{
    return !d->audio || d->audio.readyForMoreMediaData;
}

bool FilmAssetWriter::failed() const
{
    return !d->writer || d->writer.status == AVAssetWriterStatusFailed;
}

QString FilmAssetWriter::errorString() const
{
    return d->writer && d->writer.error ? QString::fromNSString(d->writer.error.localizedDescription) : QString();
}

bool FilmAssetWriter::appendFrame(const QImage &source, qint64 index)
{
    @autoreleasepool {
        const QImage image = source.format() == QImage::Format_RGB32 || source.format() == QImage::Format_ARGB32
                                 ? source
                                 : source.convertToFormat(QImage::Format_RGB32);
        CVPixelBufferRef buffer = nullptr;
        if (CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, d->adaptor.pixelBufferPool, &buffer) !=
                kCVReturnSuccess ||
            !buffer)
            return false;
        CVPixelBufferLockBaseAddress(buffer, 0);
        auto *target = static_cast<uchar *>(CVPixelBufferGetBaseAddress(buffer));
        const size_t stride = CVPixelBufferGetBytesPerRow(buffer);
        const int rows = std::min(image.height(), int(CVPixelBufferGetHeight(buffer)));
        const size_t bytes = std::min(size_t(image.width()) * 4, stride);
        // Format_RGB32 is B, G, R, A in memory on little-endian machines: the pixel buffer's 32BGRA.
        for (int y = 0; y < rows; ++y)
            std::memcpy(target + size_t(y) * stride, image.constScanLine(y), bytes);
        CVPixelBufferUnlockBaseAddress(buffer, 0);
        const BOOL appended = [d->adaptor appendPixelBuffer:buffer
                                       withPresentationTime:CMTimeMake(index, d->frameRate)];
        CVPixelBufferRelease(buffer);
        return appended;
    }
}

bool FilmAssetWriter::appendAudio(const QByteArray &samples, qint64 start)
{
    if (!d->audio || !d->audioFormat || samples.isEmpty())
        return true;
    @autoreleasepool {
        CMBlockBufferRef block = nullptr;
        if (CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, size_t(samples.size()),
                                               kCFAllocatorDefault, nullptr, 0, size_t(samples.size()), 0,
                                               &block) != kCMBlockBufferNoErr)
            return false;
        CMBlockBufferReplaceDataBytes(samples.constData(), block, 0, size_t(samples.size()));
        CMSampleBufferRef buffer = nullptr;
        const CMItemCount frames = samples.size() / 4;
        const OSStatus status = CMAudioSampleBufferCreateReadyWithPacketDescriptions(
            kCFAllocatorDefault, block, d->audioFormat, frames, CMTimeMake(start, d->audioRate), nullptr, &buffer);
        CFRelease(block);
        if (status != noErr || !buffer)
            return false;
        const BOOL appended = [d->audio appendSampleBuffer:buffer];
        CFRelease(buffer);
        return appended;
    }
}

void FilmAssetWriter::finishVideo()
{
    if (d->video && !d->videoFinished) {
        [d->video markAsFinished];
        d->videoFinished = true;
    }
}

void FilmAssetWriter::finishAudio()
{
    if (d->audio && !d->audioFinished) {
        [d->audio markAsFinished];
        d->audioFinished = true;
    }
}

bool FilmAssetWriter::finish(QString *error)
{
    @autoreleasepool {
        if (!d->writer)
            return false;
        finishVideo();
        finishAudio();
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [d->writer finishWritingWithCompletionHandler:^{
          dispatch_semaphore_signal(done);
        }];
        dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
        if (d->writer.status != AVAssetWriterStatusCompleted) {
            if (error)
                *error = QString::fromNSString(d->writer.error.localizedDescription);
            return false;
        }
        return true;
    }
}

void FilmAssetWriter::cancel()
{
    @autoreleasepool {
        if (d->writer && d->writer.status == AVAssetWriterStatusWriting)
            [d->writer cancelWriting];
        QFile::remove(d->path);
    }
}

} // namespace ncp::media
