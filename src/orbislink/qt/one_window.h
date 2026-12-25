// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QLocalServer>
#include <QObject>

#include <functional>

namespace orbislink {

// One window at a time for the same settings: two would each run the saved
// queues, and the last to close would write over what the other one saved. The
// lock is the system's and ends with the process, however it ends: an app that
// crashed never stops the next one. A second one asks the first to come to the
// front, and closes. The command line takes no part.
class OneWindow : public QObject
{
	Q_OBJECT
public:
	enum class Start
	{
		First,  // no other: this one opens
		Shown,  // the other one came to the front: this one closes
		Silent, // there is another one, and it does not answer
	};
	~OneWindow() override;
	// `folder` is where the settings are. One that is closing, or busy, is
	// given `patienceMs`.
	Start start(const QString &folder, int patienceMs = 15000);
	// Answers nobody any more: whoever opens now waits for this one to end.
	void close() { server_.close(); }
	// Another one was opened: this one comes to the front, and says whether it did. One that has no window to show says no,
	// and the other goes on asking, or opens if this one ends.
	void setOnAsked(std::function<bool()> toFront) { toFront_ = std::move(toFront); }

private:
	bool lock(const QString &path, bool *taken);
	QLocalServer server_;
	std::function<bool()> toFront_;
#ifdef _WIN32
	void *file_ = nullptr;
#else
	int file_ = -1;
#endif
};

} // namespace orbislink
