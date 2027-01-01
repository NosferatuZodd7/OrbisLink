// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QImage>
#include <QRect>

namespace orbislink {

// A payload's picture, from the community list or its author's repository: anything may be in it. Decoded as a PNG, a
// JPEG or an SVG by what its bytes say, never more than 2048 pixels a side, and made at most kPayloadPictureSide a side.
// `part`: the piece of it to show (in its own units), all of it when empty. Null for anything else.
constexpr int kPayloadPictureSide = 128;
QImage payloadPicture(const QByteArray &bytes, const QRect &part = QRect());

// An SVG with its shapes, groups, gradients and their colours only: text, pictures, scripts, links, filters and patterns
// are left out, and so is every address. Empty for one with a DTD (entities), not well formed or too big to draw at once.
QByteArray plainSvg(const QByteArray &svg);

} // namespace orbislink
