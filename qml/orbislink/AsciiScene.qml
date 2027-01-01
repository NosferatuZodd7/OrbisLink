// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The theme's scene (Theme.scene), drawn with letters, as the person set it
// (Settings → Appearance). It moves only under Motion Full and while the
// window is in front: otherwise the same picture stays, still. Loaded only
// by SceneSlot.qml, so the themes without one never make it.
import QtQuick
import OrbisLink

AsciiItem {
    scene: Theme.scene
    running: !window.resting
    fps: Theme.motion !== "full" ? 0 : Theme.software || app.scene.light ? 20 : 60
    speed: app.scene.speed / 100
    particles: app.scene.sparks / 100
    glow: app.scene.glow / 100
    fontFamily: Theme.fontMono
    letterSize: app.scene.light ? Theme.sceneLetter * 1.4 : Theme.sceneLetter
}
