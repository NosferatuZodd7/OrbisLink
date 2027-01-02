// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A group label: the name of a group of settings, of a section, over what
// it names. Sentence case (shown as written: no spaced capitals), 13 px
// bold, in the secondary text colour (Tactical and Ember: in the accent).
import QtQuick

Text {
    // A name somebody gave: never in a theme's capitals.
    property bool asIs: false
    textFormat: Text.PlainText
    color: Theme.groupLabelText
    font: asIs ? Theme.typeGroupLabelAsIs : Theme.typeGroupLabel
    elide: Text.ElideRight
}
