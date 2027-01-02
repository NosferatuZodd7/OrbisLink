// SPDX-License-Identifier: AGPL-3.0-or-later
#include "orbislink/qt/payload_picture.h"

#include <QBuffer>
#include <QImageReader>
#include <QSet>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <algorithm>

namespace orbislink {

namespace {

// Nothing that reaches out of the drawing, or hides that it does (CSS escapes, at-rules).
bool plainStyle(const QString &text)
{
	QString rest = text;
	rest.remove(QLatin1String("url(#"));
	return !rest.contains(QLatin1String("url"), Qt::CaseInsensitive) && !rest.contains(QLatin1Char('@'))
		&& !rest.contains(QLatin1Char('\\')) && !rest.contains(QLatin1String("dash"), Qt::CaseInsensitive);
}

} // namespace

QByteArray plainSvg(const QByteArray &svg)
{
	static const QSet<QString> elements { QStringLiteral("svg"), QStringLiteral("g"), QStringLiteral("defs"),
		QStringLiteral("style"), QStringLiteral("path"), QStringLiteral("rect"), QStringLiteral("circle"),
		QStringLiteral("ellipse"), QStringLiteral("line"), QStringLiteral("polyline"), QStringLiteral("polygon"),
		QStringLiteral("linearGradient"), QStringLiteral("radialGradient"), QStringLiteral("stop") };
	static const QSet<QString> attributes { QStringLiteral("xmlns"), QStringLiteral("xmlns:xlink"), QStringLiteral("id"),
		QStringLiteral("class"), QStringLiteral("viewBox"), QStringLiteral("width"), QStringLiteral("height"),
		QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("x1"), QStringLiteral("y1"), QStringLiteral("x2"),
		QStringLiteral("y2"), QStringLiteral("cx"), QStringLiteral("cy"), QStringLiteral("r"), QStringLiteral("rx"),
		QStringLiteral("ry"), QStringLiteral("fx"), QStringLiteral("fy"), QStringLiteral("d"), QStringLiteral("points"),
		QStringLiteral("transform"), QStringLiteral("gradientUnits"), QStringLiteral("gradientTransform"),
		QStringLiteral("spreadMethod"), QStringLiteral("offset"), QStringLiteral("stop-color"), QStringLiteral("stop-opacity"),
		QStringLiteral("fill"), QStringLiteral("fill-opacity"), QStringLiteral("fill-rule"), QStringLiteral("stroke"),
		QStringLiteral("stroke-width"), QStringLiteral("stroke-opacity"), QStringLiteral("stroke-linecap"),
		QStringLiteral("stroke-linejoin"), QStringLiteral("opacity"), QStringLiteral("color"), QStringLiteral("style") };
	QByteArray out;
	QXmlStreamReader in(svg);
	in.setNamespaceProcessing(false);
	QXmlStreamWriter writer(&out);
	QSet<QString> gradients;
	int depth = 0, count = 0;
	bool inStyle = false;
	// The gradients first: a colour that names anything else is no colour.
	QXmlStreamReader first(svg);
	first.setNamespaceProcessing(false);
	while(!first.atEnd())
	{
		const QXmlStreamReader::TokenType token = first.readNext();
		if(token == QXmlStreamReader::DTD)
			return QByteArray();
		if(token == QXmlStreamReader::StartElement && first.qualifiedName().endsWith(QLatin1String("Gradient")))
			gradients << first.attributes().value(QLatin1String("id")).toString();
	}
	while(!in.atEnd())
	{
		switch(in.readNext())
		{
			case QXmlStreamReader::StartElement:
			{
				const QString name = in.qualifiedName().toString();
				if(!elements.contains(name) || (depth == 0) != (name == QLatin1String("svg")))
				{
					if(depth == 0)
						return QByteArray();
					in.skipCurrentElement();
					break;
				}
				if(++count > 5000 || ++depth > 32)
					return QByteArray();
				inStyle = name == QLatin1String("style");
				writer.writeStartElement(name);
				for(const QXmlStreamAttribute &attribute : in.attributes())
				{
					const QString key = attribute.qualifiedName().toString();
					QString value = attribute.value().toString();
					// A gradient may take its colours from another.
					const bool link = key == QLatin1String("href") || key == QLatin1String("xlink:href");
					if(link ? !name.endsWith(QLatin1String("Gradient")) || !value.startsWith(QLatin1Char('#'))
							: !attributes.contains(key) || !plainStyle(value))
						continue;
					if(value.startsWith(QLatin1String("url(#")) && !gradients.contains(value.mid(5, value.indexOf(QLatin1Char(')')) - 5)))
						value = QStringLiteral("none");
					writer.writeAttribute(key, value);
				}
				break;
			}
			case QXmlStreamReader::EndElement:
				--depth;
				inStyle = false;
				writer.writeEndElement();
				break;
			case QXmlStreamReader::Characters:
				if(inStyle && !plainStyle(in.text().toString()))
					return QByteArray();
				if(inStyle)
					writer.writeCharacters(in.text().toString());
				break;
			default: break;
		}
	}
	return in.hasError() ? QByteArray() : out;
}

QImage payloadPicture(const QByteArray &bytes, const QRect &part)
{
	constexpr int kMaxSide = 2048;
	QByteArray data = bytes;
	QByteArray format;
	if(bytes.startsWith("\x89PNG\r\n\x1a\n"))
		format = "png";
	else if(bytes.startsWith("\xff\xd8\xff"))
		format = "jpeg";
	else
	{
		format = "svg";
		data = plainSvg(bytes);
	}
	if(data.isEmpty())
		return QImage();
	QBuffer buffer(&data);
	buffer.open(QIODevice::ReadOnly);
	QImageReader reader(&buffer, format);
	reader.setAutoDetectImageFormat(false);
	const QSize size = reader.size();
	if(size.isEmpty() || size.width() > kMaxSide || size.height() > kMaxSide)
		return QImage();
	const QRect whole(QPoint(0, 0), size);
	const QRect shown = part.isEmpty() || !whole.contains(part) ? whole : part;
	const qreal scale = static_cast<qreal>(kPayloadPictureSide) / std::max(shown.width(), shown.height());
	const auto scaled = [scale](const QSize &from) {
		return QSize(std::max(1, qRound(from.width() * scale)), std::max(1, qRound(from.height() * scale)));
	};
	const QRect cut(QPoint(qRound(shown.x() * scale), qRound(shown.y() * scale)), scaled(shown.size()));
	if(format == "svg") // drawn at that size, whatever its own
	{
		reader.setScaledSize(scaled(size));
		return reader.read().copy(cut);
	}
	const QImage image = reader.read().copy(shown);
	return scale < 1 ? image.scaled(cut.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation) : image;
}

} // namespace orbislink
