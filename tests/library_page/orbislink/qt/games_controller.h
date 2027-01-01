// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The converter as the library uses it: it does nothing here.
#pragma once

#include <QObject>
#include <QString>

namespace orbislink {

class GamesController : public QObject
{
public:
	template<typename... Given>
	void convertFromConsole(Given &&...) {}
};

} // namespace orbislink
