// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QtGlobal>

namespace orbislink {

// Keeps the PC from going to sleep by itself while something runs that it is needed for. The screen may turn off, and the
// person can still put the PC to sleep.
//
//   Windows — SetThreadExecutionState, for the thread that calls this.
//   Linux and the like — the desktop's own inhibitor over D-Bus, when Qt D-Bus is there.
//   Otherwise — nothing.
class StayAwake
{
public:
	StayAwake() = default;
	~StayAwake() { keep(false); }
	StayAwake(const StayAwake &) = delete;
	StayAwake &operator=(const StayAwake &) = delete;

	void keep(bool awake);

private:
	bool kept_ = false;
#ifdef ORBISLINK_HAS_DBUS
	int asked_ = -1; // which of the desktop's services gave cookie_
	quint32 cookie_ = 0;
#endif
};

} // namespace orbislink
