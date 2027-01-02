// SPDX-License-Identifier: AGPL-3.0-or-later
//
// One temperature of the console on NOVA's page: what it is now, and since the page was opened. In steps, each as wide as
// the time between two readings: a slope from one to the next would show what nobody measured.
import QtQuick

Item {
    id: chart

    property string label: ""
    // The readings, oldest first, `every` seconds apart; null where one did not come.
    property var values: []
    property int every: 5
    readonly property var now: values.length > 0 ? values[values.length - 1] : null
    readonly property string nowText: now === null ? qsTr("no reading") : qsTr("%1 °C").arg(Math.round(now))

    // At least a minute wide and 30 degrees high, to whole tens.
    readonly property int slots: Math.max(13, values.length)
    readonly property var span: {
        let low = Infinity, high = -Infinity
        for (let i = 0; i < values.length; ++i)
            if (values[i] !== null) {
                low = Math.min(low, values[i])
                high = Math.max(high, values[i])
            }
        if (low > high)
            return { low: 40, high: 70 }
        low = Math.floor((low - 3) / 10) * 10
        high = Math.ceil((high + 3) / 10) * 10
        for (let up = true; high - low < 30; up = !up) // the reading near the middle
            up ? high += 10 : low -= 10
        return { low: low, high: high }
    }
    function at(value) { return Math.round((plot.height - line) * (1 - (value - span.low) / (span.high - span.low))) }
    readonly property int line: 2

    implicitHeight: foot.y + foot.height
    Accessible.role: Accessible.StaticText
    Accessible.name: label + ": " + nowText

    Text {
        id: name
        textFormat: Text.PlainText
        anchors.baseline: figure.baseline
        width: Math.max(0, figure.x - Theme.space2)
        text: chart.label
        color: Theme.textPrimary
        font: Theme.typeBody
        elide: Text.ElideRight
    }
    Text {
        id: figure
        textFormat: Text.PlainText
        x: parent.width - width
        text: chart.nowText
        color: chart.now === null ? Theme.textSecondary : Theme.textPrimary
        font: chart.now === null ? Theme.typeCaption : Theme.typeTitle
    }
    Item {
        id: plot
        x: scale.width + Theme.space2
        y: figure.y + Math.max(figure.height, Theme.lineHeading) + Theme.space2
        width: parent.width - x
        height: 72

        Repeater {
            model: 4
            Rectangle {
                required property int index
                y: Math.round(index * (plot.height - height) / 3)
                width: plot.width
                height: Theme.hairline
                color: Theme.divider
            }
        }
        Repeater {
            model: chart.values.length
            Item {
                id: step
                required property int index
                readonly property var value: index < chart.values.length ? chart.values[index] : null
                readonly property var before: index > 0 ? chart.values[index - 1] : null
                readonly property real each: plot.width / chart.slots
                readonly property int here: value === null ? 0 : chart.at(value)
                readonly property int there: before === null || before === undefined ? here : chart.at(before)
                visible: value !== null
                x: plot.width - (chart.values.length - index) * each
                width: each
                height: plot.height
                Rectangle {
                    y: step.here
                    width: Math.ceil(step.width) + chart.line
                    visible: step.index < chart.values.length - 1
                    height: chart.line
                    color: Theme.progressFill
                }
                Rectangle {
                    y: Math.min(step.here, step.there)
                    width: chart.line
                    height: Math.abs(step.here - step.there) + chart.line
                    color: Theme.progressFill
                }
                Rectangle {
                    // The one of now.
                    visible: step.index === chart.values.length - 1
                    x: Math.min(step.width, Theme.space2) - width
                    y: step.here + Math.round((chart.line - height) / 2)
                    width: Theme.space2
                    height: width
                    radius: width / 2
                    color: Theme.progressFill
                }
            }
        }
    }
    TextMetrics {
        id: scale
        font: Theme.typeCaption
        text: "100°"
    }
    component Mark: Text {
        textFormat: Text.PlainText
        color: Theme.textSecondary
        font: Theme.typeCaption
    }
    Mark { y: plot.y - Math.round(height / 2); text: qsTr("%1°", "degrees, beside a chart").arg(chart.span.high) }
    Mark { y: plot.y + plot.height - Math.round(height / 2); text: qsTr("%1°", "degrees, beside a chart").arg(chart.span.low) }
    Item {
        id: foot
        x: plot.x
        y: plot.y + plot.height + Theme.space2
        width: plot.width
        height: since.height
        Mark {
            id: since
            readonly property int seconds: chart.slots * chart.every
            text: seconds < 120 ? qsTr("1 min ago") : qsTr("%1 min ago").arg(Math.round(seconds / 60))
        }
        Mark { x: parent.width - width; text: qsTr("now", "the right end of a chart") }
    }
}
