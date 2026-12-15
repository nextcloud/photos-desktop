// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

pragma Singleton
import QtQuick

/// The automation commands (`nextcloud-photos --automation "<command> [argument]"`; debug builds or NCP_AUTOMATION=1,
/// see main.cpp), by name. Nothing here knows a command: the parts of the app add the commands that drive them —
/// Automation.qml and OverlaysAutomation.qml (loaded only when automation is on) and the services and pages that
/// answer for themselves. The main window hands a command to run().
QtObject {
    /// Automation is on (set by the main window; the files with the command tables are loaded only then).
    property bool enabled: false

    /// command → function(argument, name) returning the answer.
    property var commands: ({})
    /// Asked in turn for a command that is not in the table: function(name, argument) returning "unknown" or the answer.
    property var others: []

    /// Adds a table of commands ({ "name": argument => answer, … }).
    function register(table) {
        for (const name in table)
            commands[name] = table[name]
    }
    function registerOther(handler) {
        others.push(handler)
    }

    /// One command: its answer, "unknown command" when nobody knows it.
    function run(name, argument) {
        const handler = commands[name]
        if (handler)
            return handler(argument, name)
        for (let i = 0; i < others.length; ++i) {
            const answer = others[i](name, argument)
            if (answer !== "unknown")
                return answer
        }
        return "unknown command"
    }
}
