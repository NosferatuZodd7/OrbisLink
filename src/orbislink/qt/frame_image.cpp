// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/frame_image.h"

#include <QCoreApplication>
#include <QImageWriter>
#include <QSaveFile>
#include <QVideoFrame>
#include <QVideoFrameFormat>

#include <algorithm>

namespace orbislink {

namespace {

// Y'CbCr (limited range) to R'G'B', in fixed point: the coefficients
// times 1024.
struct Matrix
{
	int y;
	int rv;
	int gu;
	int gv;
	int bu;
};

constexpr Matrix kBt709 { 1192, 1836, -218, -546, 2163 };
constexpr Matrix kBt601 { 1192, 1634, -401, -832, 2066 };

inline uint8_t clampByte(int value) { return static_cast<uint8_t>(std::clamp(value, 0, 255)); }

inline QRgb toRgb(const Matrix &m, int y, int u, int v)
{
	const int luma = m.y * (y - 16);
	const int cb = u - 128;
	const int cr = v - 128;
	const int r = (luma + m.rv * cr + 512) >> 10;
	const int g = (luma + m.gu * cb + m.gv * cr + 512) >> 10;
	const int b = (luma + m.bu * cb + 512) >> 10;
	return qRgb(clampByte(r), clampByte(g), clampByte(b));
}

} // namespace

QImage imageFromVideoFrame(const QVideoFrame &source)
{
	QVideoFrame frame(source);
	if(!frame.isValid() || frame.width() <= 0 || frame.height() <= 0)
		return QImage();
	const QVideoFrameFormat::PixelFormat format = frame.pixelFormat();
	if(format != QVideoFrameFormat::Format_YUV420P && format != QVideoFrameFormat::Format_NV12
		&& format != QVideoFrameFormat::Format_P010)
		return QImage();
	if(!frame.map(QVideoFrame::ReadOnly))
		return QImage();

	const int width = frame.width();
	const int height = frame.height();
	const Matrix &m = height >= 720 ? kBt709 : kBt601;
	QImage image(width, height, QImage::Format_RGB32);
	if(image.isNull())
	{
		frame.unmap();
		return QImage();
	}

	const uchar *luma = frame.bits(0);
	const int lumaStride = frame.bytesPerLine(0);
	for(int row = 0; row < height; ++row)
	{
		auto *out = reinterpret_cast<QRgb *>(image.scanLine(row));
		const int chromaRow = row / 2;
		if(format == QVideoFrameFormat::Format_YUV420P)
		{
			const uchar *y = luma + static_cast<qsizetype>(row) * lumaStride;
			const uchar *u = frame.bits(1) + static_cast<qsizetype>(chromaRow) * frame.bytesPerLine(1);
			const uchar *v = frame.bits(2) + static_cast<qsizetype>(chromaRow) * frame.bytesPerLine(2);
			for(int x = 0; x < width; ++x)
				out[x] = toRgb(m, y[x], u[x / 2], v[x / 2]);
		}
		else if(format == QVideoFrameFormat::Format_NV12)
		{
			const uchar *y = luma + static_cast<qsizetype>(row) * lumaStride;
			const uchar *uv = frame.bits(1) + static_cast<qsizetype>(chromaRow) * frame.bytesPerLine(1);
			for(int x = 0; x < width; ++x)
				out[x] = toRgb(m, y[x], uv[(x / 2) * 2], uv[(x / 2) * 2 + 1]);
		}
		else
		{
			// P010: 16-bit samples with the 10 bits at the top; the top 8 are
			// what an 8-bit PNG keeps.
			const auto *y = reinterpret_cast<const quint16 *>(luma + static_cast<qsizetype>(row) * lumaStride);
			const auto *uv = reinterpret_cast<const quint16 *>(
				frame.bits(1) + static_cast<qsizetype>(chromaRow) * frame.bytesPerLine(1));
			for(int x = 0; x < width; ++x)
				out[x] = toRgb(m, y[x] >> 8, uv[(x / 2) * 2] >> 8, uv[(x / 2) * 2 + 1] >> 8);
		}
	}
	frame.unmap();
	return image;
}

std::optional<PictureSample> pictureSampleFromVideoFrame(const QVideoFrame &source)
{
	QVideoFrame frame(source);
	if(!frame.isValid() || frame.width() <= 0 || frame.height() <= 0)
		return std::nullopt;
	const QVideoFrameFormat::PixelFormat format = frame.pixelFormat();
	if(format != QVideoFrameFormat::Format_YUV420P && format != QVideoFrameFormat::Format_NV12
		&& format != QVideoFrameFormat::Format_P010)
		return std::nullopt;
	if(!frame.map(QVideoFrame::ReadOnly))
		return std::nullopt;
	const PictureSample sample = samplePicture(frame.bits(0), frame.bytesPerLine(0), frame.width(),
		frame.height(), format == QVideoFrameFormat::Format_P010 ? 2 : 1);
	frame.unmap();
	return sample;
}

bool saveVideoFrameAsPng(const QVideoFrame &frame, const QString &path, QString *error)
{
	const QImage image = imageFromVideoFrame(frame);
	if(image.isNull())
	{
		if(error)
			*error = QCoreApplication::translate("StreamCapture", "There is no picture to capture.");
		return false;
	}
	// Written to a temporary file and renamed at the end: a half-written PNG
	// never appears under the final name.
	QSaveFile file(path);
	if(!file.open(QIODevice::WriteOnly))
	{
		if(error)
			*error = file.errorString();
		return false;
	}
	QImageWriter writer(&file, "png");
	if(!writer.write(image))
	{
		if(error)
			*error = writer.errorString();
		file.cancelWriting();
		return false;
	}
	if(!file.commit())
	{
		if(error)
			*error = file.errorString();
		return false;
	}
	return true;
}

} // namespace orbislink
