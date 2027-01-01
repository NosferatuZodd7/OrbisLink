// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "orbislink/qt/prepare_controller.h"

namespace orbislink {

class AppController;
class NovaController;
class StreamController;

// PrepareController's facts from what the app's own controllers already know: none of it asks the console anything.
// `stream` is null in a build without Remote Play. All of them outlive what it gives.
PrepareController::Host prepareHost(AppController *app, NovaController *nova, StreamController *stream);

} // namespace orbislink
