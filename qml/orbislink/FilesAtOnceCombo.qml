// SPDX-License-Identifier: AGPL-3.0-or-later
//
// How many files of the console in use are copied at the same time: used at once, wherever it is changed.
import QtQuick

StyledCombo {
    // What is true of it, beside it wherever it is.
    readonly property string note: qsTr("For copies from this console and between its disks. What this PC sends to it "
                                        + "still goes one at a time. Some consoles' FTP servers fail with many, and "
                                        + "one big file gets no faster.")
    model: Array.from({ length: app.ftpMostAtOnce }, function (_, i) { return String(i + 1) })
    Accessible.name: qsTr("Files at the same time")
    Accessible.description: note
    Binding on currentIndex { value: app.ftpAtOnce - 1 }
    onActivated: function (index) { app.ftpAtOnce = index + 1 }
}
