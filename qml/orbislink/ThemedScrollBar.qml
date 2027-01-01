// SPDX-License-Identifier: AGPL-3.0-or-later
//
// The scroll bar of every list and page: the style's own, and in the themes
// with a colour of their own as thin as the one of Settings, in their tone.
import QtQuick
import QtQuick.Controls.Basic

ScrollBar {
    id: bar
    Binding { target: bar.contentItem; property: "color"; value: bar.pressed ? Theme.textSecondary : Theme.strokeControl; when: Theme.accentLabels }
    Binding { target: bar.contentItem; property: "implicitWidth"; value: Theme.space1; when: Theme.accentLabels }
    Binding { target: bar.contentItem; property: "radius"; value: Theme.corner(bar.contentItem.width); when: Theme.accentLabels }
}
