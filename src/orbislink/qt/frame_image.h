// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QImage>
#include <QString>
#include <optional>

#include "orbislink/stream/display_block.h"

QT_BEGIN_NAMESPACE
class QVideoFrame;
QT_END_NAMESPACE

namespace orbislink {

// The Remote Play picture as an RGB image, at its full size, converted on
// the processor. It takes the formats VideoBridge produces (YUV420P, NV12
// and P010) in limited range: BT.709 colours for pictures 720 lines tall
// and more, BT.601 below, which is what the console sends.
//
// Safe on any thread: it only reads the frame's memory, nothing of the GPU.
QImage imageFromVideoFrame(const QVideoFrame &frame);

// The same frame saved as PNG. False, with the reason, when the frame
// cannot be read or the file written.
bool saveVideoFrameAsPng(const QVideoFrame &frame, const QString &path, QString *error = nullptr);

// The frame's brightness grid (see samplePicture), read from its luma plane
// without converting it. Nothing when the frame cannot be read.
std::optional<PictureSample> pictureSampleFromVideoFrame(const QVideoFrame &frame);

} // namespace orbislink
