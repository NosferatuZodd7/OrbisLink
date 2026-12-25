// SPDX-License-Identifier: AGPL-3.0-or-later
//
// A group label: the name of a group of settings, of a section, over what
// it names. Sentence case (shown as written: no spaced capitals), 13 px
// bold, in the secondary text colour.
import QtQuick

Text {
    textFormat: Text.PlainText
    color: Theme.textSecondary
    font: Theme.typeGroupLabel
    elide: Text.ElideRight
}
