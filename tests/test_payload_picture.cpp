// SPDX-License-Identifier: AGPL-3.0-or-later
// The pictures of payloads: whatever is in them, only a small picture comes out.
#include "test_support.h"

#include "orbislink/qt/payload_picture.h"

#include <QBuffer>
#include <QGuiApplication>
#include <QImageReader>
#include <QTemporaryDir>

using namespace orbislink;

namespace {

QByteArray encoded(const QImage &image, const char *format)
{
	QByteArray bytes;
	QBuffer buffer(&bytes);
	buffer.open(QIODevice::WriteOnly);
	image.save(&buffer, format);
	return bytes;
}

QImage plain(int width, int height, QColor colour = Qt::red)
{
	QImage image(width, height, QImage::Format_RGB32);
	image.fill(colour);
	return image;
}

QByteArray svg(const QByteArray &inside, const QByteArray &more = QByteArray())
{
	return R"(<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="100" height="100")" + more + ">"
		+ inside + "</svg>";
}

// Qt's SVG plugin is a package of its own on Linux: without it those payloads have the drawn sign.
bool drawsSvg() { return QImageReader::supportedImageFormats().contains("svg"); }

} // namespace

ORBISLINK_TEST(a_png_or_a_jpeg_comes_out_small)
{
	CHECK(payloadPicture(encoded(plain(512, 256), "PNG")).size() == QSize(128, 64));
	CHECK(payloadPicture(encoded(plain(40, 20), "PNG")).size() == QSize(40, 20));
	const QImage jpeg = payloadPicture(encoded(plain(300, 300), "JPG"));
	CHECK(jpeg.size() == QSize(128, 128));
	CHECK(qRed(jpeg.pixel(64, 64)) > 200 && qGreen(jpeg.pixel(64, 64)) < 60);
	// A part of it; one that is not inside is not taken.
	QImage two = plain(400, 200);
	for(int y = 0; y < 200; ++y)
		for(int x = 200; x < 400; ++x)
			two.setPixel(x, y, qRgb(0, 0, 255));
	const QImage part = payloadPicture(encoded(two, "PNG"), QRect(200, 0, 200, 200));
	CHECK(part.size() == QSize(128, 128));
	CHECK_EQ(qBlue(part.pixel(2, 64)), 255);
	CHECK(payloadPicture(encoded(two, "PNG"), QRect(300, 0, 200, 200)).size() == QSize(128, 64));
}

ORBISLINK_TEST(anything_else_is_no_picture)
{
	CHECK(payloadPicture(QByteArray()).isNull());
	CHECK(payloadPicture("not a picture").isNull());
	CHECK(payloadPicture("GIF89a\x01\x00\x01\x00").isNull());
	CHECK(payloadPicture(encoded(plain(20, 20), "BMP")).isNull());
	CHECK(payloadPicture(encoded(plain(20, 20), "PNG").left(40)).isNull());
	// Too many pixels: refused by what the file says of itself, before any is read.
	CHECK(payloadPicture(encoded(plain(3000, 1), "PNG")).isNull());
}

ORBISLINK_TEST(an_svg_keeps_its_shapes_and_nothing_else)
{
	const QByteArray kept = plainSvg(svg(
		"<title>t</title><script>alert(1)</script><style>.a{fill:url(#g)}</style>"
		"<defs><linearGradient id='g'><stop offset='0' stop-color='#f00'/></linearGradient><linearGradient id='h' xlink:href='#g'/>"
		"<pattern id='p' width='1' height='1'><rect width='1' height='1'/></pattern><filter id='f'/></defs>"
		"<image xlink:href='file:///etc/hostname' width='9' height='9'/><use xlink:href='#p'/><a href='https://example.org'><rect/></a>"
		"<foreignObject><p/></foreignObject><text>hello</text><animate/>"
		"<rect width='9' height='9' fill='url(#p)' filter='url(#f)' onload='x()' stroke-dasharray='0.0001'/>"
		"<path class='a' d='M0 0' fill='url(#g)' stroke='url(https://example.org/a.svg#x)'/>"));
	for(const char *gone : { "script", "alert", "pattern", "filter", "image", "hostname", "use", "foreignObject", "hello", "animate",
			"onload", "dash", "example.org", "title" })
	{
		CHECK(!kept.contains(gone));
		if(kept.contains(gone))
			std::printf("       still there: %s\n", gone);
	}
	CHECK(kept.contains("fill=\"none\"") && kept.contains("fill=\"url(#g)\"") && kept.contains("xlink:href=\"#g\""));
	// Styles that reach out, entities, no end, no SVG at all, and more than anyone draws by hand.
	for(const QByteArray &bad : { svg("<style>@import 'a.css';</style>"), svg("<style>.a{fill:url(http://example.org/a)}</style>"),
			svg("<style>.a{fill:\\75rl(a)}</style>"),
			"<!DOCTYPE svg [<!ENTITY a \"aaaa\"><!ENTITY b \"&a;&a;&a;\">]>" + svg("<path d='&b;'/>"),
			"<!DOCTYPE svg SYSTEM \"file:///etc/hostname\">" + svg(""), svg("&nothing;"), svg("").chopped(3), QByteArray("<html/>"),
			svg(QByteArray("<g>").repeated(40) + QByteArray("</g>").repeated(40)), svg(QByteArray("<rect/>").repeated(5001)) })
		CHECK(plainSvg(bad).isEmpty() && payloadPicture(bad).isNull());
}

ORBISLINK_TEST(an_svg_is_drawn_without_reading_any_file)
{
	if(!drawsSvg())
	{
		std::printf("       Qt has no SVG plugin here: not drawn\n");
		CHECK(payloadPicture(svg("<rect width='100' height='100' fill='#00ff00'/>")).isNull());
		return;
	}
	const QImage green = payloadPicture(svg("<rect width='100' height='100' fill='#00ff00'/>"));
	CHECK(green.size() == QSize(128, 128));
	CHECK_EQ(qGreen(green.pixel(64, 64)), 255);
	// A picture of this PC named in it does not show.
	QTemporaryDir folder;
	const QString blue = folder.filePath(QStringLiteral("blue.png"));
	CHECK(plain(100, 100, Qt::blue).save(blue));
	const QImage reached = payloadPicture(svg("<image width='100' height='100' xlink:href='file://" + blue.toUtf8() + "'/>"
		"<image width='100' height='100' href='data:image/png;base64," + encoded(plain(9, 9, Qt::blue), "PNG").toBase64() + "'/>"
		"<rect width='1' height='1'/>"));
	CHECK(!reached.isNull());
	CHECK_EQ(qBlue(reached.pixel(64, 64)), 0);
	// A part, at its own size and not the whole's.
	const QImage part = payloadPicture(svg("<rect width='1' height='1'/><rect x='50' width='50' height='50' fill='#00ff00'/>"), QRect(50, 0, 50, 50));
	CHECK(part.size() == QSize(128, 128));
	CHECK_EQ(qGreen(part.pixel(5, 120)), 255);
	// It says it is enormous.
	QByteArray huge = svg("<rect width='100' height='100'/>");
	huge.replace("width=\"100\" height=\"100\"", "width=\"100000\" height=\"100000\"");
	CHECK(payloadPicture(huge).isNull());
}

int main(int argc, char **argv)
{
	QGuiApplication app(argc, argv);
	return orbislink_test::runAll();
}
