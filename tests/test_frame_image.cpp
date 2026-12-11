// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Screenshots of the Remote Play picture: a YUV frame, as VideoBridge makes
// them, turned into RGB and saved as PNG, then read back.
#include "orbislink/qt/frame_image.h"
#include "test_support.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QVideoFrame>
#include <QVideoFrameFormat>

#include <cstdlib>
#include <cstring>

using namespace orbislink;

namespace {

bool closeTo(int a, int b) { return std::abs(a - b) <= 3; }

bool looksLike(QRgb pixel, int r, int g, int b)
{
	return closeTo(qRed(pixel), r) && closeTo(qGreen(pixel), g) && closeTo(qBlue(pixel), b);
}

// Left half one colour, right half another (Y, U, V each), YUV420P.
QVideoFrame twoColourFrame(int width, int height, const int left[3], const int right[3])
{
	QVideoFrame frame(QVideoFrameFormat(QSize(width, height), QVideoFrameFormat::Format_YUV420P));
	if(!frame.map(QVideoFrame::WriteOnly))
		return QVideoFrame();
	for(int plane = 0; plane < 3; ++plane)
	{
		const int w = plane == 0 ? width : width / 2;
		const int h = plane == 0 ? height : height / 2;
		for(int y = 0; y < h; ++y)
		{
			uchar *row = frame.bits(plane) + y * frame.bytesPerLine(plane);
			for(int x = 0; x < w; ++x)
				row[x] = static_cast<uchar>(x < w / 2 ? left[plane] : right[plane]);
		}
	}
	frame.unmap();
	return frame;
}

} // namespace

ORBISLINK_TEST(yuv420p_becomes_rgb_bt601_below_720_lines)
{
	// White and BT.601 red, limited range.
	const int white[3] = { 235, 128, 128 };
	const int red[3] = { 81, 90, 240 };
	const QVideoFrame frame = twoColourFrame(16, 8, white, red);
	CHECK(frame.isValid());
	const QImage image = imageFromVideoFrame(frame);
	CHECK(!image.isNull());
	CHECK_EQ(image.width(), 16);
	CHECK_EQ(image.height(), 8);
	CHECK(looksLike(image.pixel(2, 3), 255, 255, 255));
	CHECK(looksLike(image.pixel(13, 3), 255, 0, 0));
}

ORBISLINK_TEST(hd_pictures_use_bt709)
{
	// BT.709 green (limited range): Y 173, U 42, V 26.
	const int black[3] = { 16, 128, 128 };
	const int green[3] = { 173, 42, 26 };
	const QVideoFrame frame = twoColourFrame(64, 720, black, green);
	const QImage image = imageFromVideoFrame(frame);
	CHECK_EQ(image.height(), 720);
	CHECK(looksLike(image.pixel(5, 400), 0, 0, 0));
	CHECK(looksLike(image.pixel(60, 400), 0, 255, 0));
}

ORBISLINK_TEST(nv12_is_read_too)
{
	QVideoFrame frame(QVideoFrameFormat(QSize(8, 4), QVideoFrameFormat::Format_NV12));
	CHECK(frame.map(QVideoFrame::WriteOnly));
	for(int y = 0; y < 4; ++y)
		std::memset(frame.bits(0) + y * frame.bytesPerLine(0), 235, 8);
	for(int y = 0; y < 2; ++y)
		std::memset(frame.bits(1) + y * frame.bytesPerLine(1), 128, 8);
	frame.unmap();
	const QImage image = imageFromVideoFrame(frame);
	CHECK(looksLike(image.pixel(4, 2), 255, 255, 255));
}

ORBISLINK_TEST(screenshot_is_a_png_at_full_size)
{
	const int white[3] = { 235, 128, 128 };
	const int red[3] = { 81, 90, 240 };
	const QVideoFrame frame = twoColourFrame(32, 16, white, red);
	QTemporaryDir dir;
	CHECK(dir.isValid());
	const QString path = QDir(dir.path()).filePath(QStringLiteral("shot.png"));
	QString error;
	CHECK(saveVideoFrameAsPng(frame, path, &error));
	QImage back;
	CHECK(back.load(path, "PNG"));
	CHECK_EQ(back.width(), 32);
	CHECK_EQ(back.height(), 16);
	CHECK(looksLike(back.pixel(1, 1), 255, 255, 255));
	CHECK(looksLike(back.pixel(30, 14), 255, 0, 0));
}

ORBISLINK_TEST(no_picture_no_file)
{
	QTemporaryDir dir;
	const QString path = QDir(dir.path()).filePath(QStringLiteral("none.png"));
	QString error;
	CHECK(!saveVideoFrameAsPng(QVideoFrame(), path, &error));
	CHECK(!error.isEmpty());
	CHECK(!QFile::exists(path));
}

ORBISLINK_TEST(the_picture_grid_reads_the_luma_plane)
{
	// What the "not streaming this screen" notice compares once a second.
	const int white[3] = { 235, 128, 128 };
	const int red[3] = { 81, 90, 240 };
	const std::optional<PictureSample> sample = pictureSampleFromVideoFrame(twoColourFrame(32, 16, white, red));
	CHECK(sample.has_value());
	CHECK_EQ(int((*sample)[0]), 235);
	CHECK_EQ(int((*sample)[7]), 81);
	CHECK(!pictureSampleFromVideoFrame(QVideoFrame()).has_value());
}

TEST_MAIN()
